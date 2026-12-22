#include "windowsmidi.h"
#include "midiump.h"

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Midi2.h>
#include <winrt/Windows.Devices.Midi2.Enumeration.h>
#include <winrt/Windows.Devices.Midi2.Transports.Virtual.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace g1app
{
	namespace midi = winrt::Windows::Devices::Midi2;
	namespace virtualMidi = midi::Transports::Virtual;

	namespace
	{
		// 24H2 and 25H2 share service code, but only 25H2+ can get the public API.
		// GetVersionEx depends on the application's manifest.
		bool supportedWindows()
		{
			using Version = LONG (WINAPI*)(OSVERSIONINFOW*);
			const auto module = GetModuleHandleW(L"ntdll.dll");
			if(!module)
				return false;
			const auto version = reinterpret_cast<Version>(GetProcAddress(module, "RtlGetVersion"));
			OSVERSIONINFOW info{};
			info.dwOSVersionInfoSize = sizeof(info);
			return version && version(&info) == 0 && info.dwBuildNumber >= 26200;
		}

		// Every WinRT object is constructed, used and released in this apartment.
		// In particular, a failed Open still needs to revoke the callback.
		struct Endpoint
		{
			midi::MidiSession session{nullptr};
			virtualMidi::MidiVirtualDevice device{nullptr};
			midi::MidiEndpointConnection connection{nullptr};
			winrt::event_token token{};
			bool subscribed = false;

			~Endpoint()
			{
				try { if(subscribed) connection.MessageReceived(token); } catch(...) {}
				try { if(connection && session) session.DisconnectEndpointConnection(connection.ConnectionId()); } catch(...) {}
				try { if(session) session.Close(); } catch(...) {}
			}
		};
	}

	struct WindowsMidi::Impl
	{
		explicit Impl(std::string name, Ports config)
			: clientName(std::move(name)), portCount(config == Ports::Both ? 2 : 1) {}

		const std::string clientName;
		const size_t portCount;
		std::vector<std::shared_ptr<MidiUmpPort>> ports;
		std::vector<std::string> names;
		std::atomic<bool> available{false}, opened{false};
		std::mutex mutex;
		std::condition_variable wake;
		bool ready = false, stopping = false;
		std::string problem;
		std::array<std::vector<uint8_t>, 2> outgoing;
		std::thread thread;

		~Impl()
		{
			if(!thread.joinable())
				return;
			{
				std::lock_guard<std::mutex> lock(mutex);
				stopping = true;
			}
			wake.notify_one();
			thread.join();
		}

		void status(std::string error)
		{
			{
				std::lock_guard<std::mutex> lock(mutex);
				opened = error.empty();
				problem = std::move(error);
				ready = true;
			}
			wake.notify_one();
		}

		void start()
		{
			const char* setting = std::getenv("G1_WINDOWS_MIDI");
			if(setting && std::string(setting) == "0")
				return status("disabled by G1_WINDOWS_MIDI=0");
			if(!supportedWindows())
				return status("native ports need Windows 11 25H2 or later");

			// A privately supplied preview is for deliberate testing only. Official
			// packages carry no MIDI runtime and never load it inside a DAW.
			const bool allowPreview = setting && std::string(setting) == "1";
			try
			{
				thread = std::thread([this, allowPreview]
				{
					try
					{
						winrt::init_apartment(winrt::apartment_type::multi_threaded);
						struct Apartment { ~Apartment() { winrt::uninit_apartment(); } } apartment;
						run(allowPreview);
					}
					catch(const winrt::hresult_error& e)
					{
						status(e.code() == REGDB_E_CLASSNOTREG ? "MIDI 2 API not installed" : winrt::to_string(e.message()));
					}
					catch(const std::exception& e) { status(e.what()); }
					catch(...) { status("MIDI service unavailable"); }
				});
			}
			catch(const std::exception& e) { return status(e.what()); }
			std::unique_lock<std::mutex> lock(mutex);
			wake.wait(lock, [this] { return ready; });
		}

		void run(bool allowPreview)
		{
			if(!midi::MidiApi::IsSystemProvided() && !allowPreview)
				throw std::runtime_error("waiting for the Windows-provided MIDI API");
			if(!midi::MidiApi::EnsureServiceAvailable()
				|| midi::MidiApi::GetCurrentlySelectedApiMode() != midi::MidiApiMode::FullWindowsMidiServicesMode)
				throw std::runtime_error("service disabled or in legacy mode");
			if(!virtualMidi::MidiVirtualDeviceManager::IsTransportAvailable())
				throw std::runtime_error("virtual device transport unavailable");
			available = true;

			Endpoint endpoint;
			const auto fullName = winrt::to_hstring(clientName);
			endpoint.session = midi::MidiSession::Create(fullName);
			if(!endpoint.session)
				throw std::runtime_error("cannot create MIDI session");

			// One device, separate bidirectional MIDI 1.0 groups. Display names
			// may contain spaces, the product instance identifier may not.
			midi::Enumeration::MidiDeclaredEndpointInfo info;
			info.Name(fullName);
			std::string productId;
			for(const char ch : clientName)
				if((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-')
					productId += ch;
			info.ProductInstanceId(winrt::to_hstring(productId));
			info.HasStaticFunctionBlocks(true);
			info.SupportsMidi10Protocol(true);
			info.SupportsMidi20Protocol(false);
			info.SpecificationVersionMajor(1);
			info.SpecificationVersionMinor(1);
			virtualMidi::MidiVirtualDeviceCreationConfig config(fullName, L"G1-Emu virtual MIDI port", L"Animatek", info);
			for(size_t i = 0; i < portCount; ++i)
			{
				midi::Enumeration::MidiFunctionBlock block;
				block.Number(static_cast<uint8_t>(i));
				block.IsActive(true);
				block.Name(winrt::to_hstring(names[i]));
				block.FirstGroup(midi::MidiGroup(static_cast<uint8_t>(i)));
				block.GroupCount(1);
				block.Direction(midi::Enumeration::MidiFunctionBlockDirection::Bidirectional);
				block.RepresentsMidi10Connection(midi::Enumeration::MidiFunctionBlockRepresentsMidi10Connection::YesBandwidthUnrestricted);
				config.FunctionBlocks().Append(block);
			}
			endpoint.device = virtualMidi::MidiVirtualDeviceManager::CreateVirtualDevice(config);
			if(!endpoint.device)
				throw std::runtime_error("virtual device creation failed");
			auto& connection = endpoint.connection;
			connection = endpoint.session.CreateEndpointConnection(endpoint.device.DeviceEndpointDeviceId());
			if(!connection)
				throw std::runtime_error("cannot create virtual connection");

			// A late callback owns the ports it needs. It never follows a pointer
			// into a destroyed host, even if the session has already been closed.
			endpoint.token = connection.MessageReceived([inputs = ports](const auto&, const midi::MidiMessageReceivedEventArgs& args)
			{
				std::array<uint32_t, 4> words{};
				const auto count = args.FillWordArray(0, words);
				const auto group = (words[0] >> 24) & 15;
				if(group < inputs.size())
					inputs[group]->receive(words.data(), count);
			});
			endpoint.subscribed = true;
			if(connection.AddMessageProcessingPlugin(endpoint.device) != midi::MidiMessageProcessingPluginAddResult::Succeeded)
				throw std::runtime_error("virtual device association failed");
			if(!connection.Open())
				throw std::runtime_error("cannot open virtual connection");
			status({});

			// The emulator only appends bytes. No COM calls, retries or waits for
			// the service on its thread, even during a long patch dump.
			std::array<std::vector<uint8_t>, 2> batch;
			for(;;)
			{
				{
					std::unique_lock<std::mutex> lock(mutex);
					wake.wait(lock, [this] { return stopping || !outgoing[0].empty() || !outgoing[1].empty(); });
					if(stopping)
						break;
					batch.swap(outgoing);
				}
				for(size_t i = 0; i < portCount; ++i)
				{
					if(batch[i].empty())
						continue;
					ports[i]->transmit(batch[i], [&](const uint32_t* words, uint8_t count)
					{
						for(int attempt = 0; ; ++attempt)
						{
							const auto result = connection.SendSingleMessageWordArray(0, 0, count,
								winrt::array_view<const uint32_t>(words, words + count));
							if(midi::MidiEndpointConnection::SendMessageSucceeded(result))
								return;
							if((result & midi::MidiSendMessageResults::BufferFull) == midi::MidiSendMessageResults{} || attempt >= 3)
								throw std::runtime_error("send failed, check the service and reopen the connection");
							std::this_thread::yield();
						}
					});
					batch[i].clear();
				}
			}
		}
	};

	WindowsMidi::WindowsMidi(const char* clientName, Ports config) : m_impl(std::make_unique<Impl>(clientName, config)) {}
	WindowsMidi::~WindowsMidi() = default;
	bool WindowsMidi::serviceAvailable() const { return m_impl->available; }
	bool WindowsMidi::virtualPorts() const { return m_impl->opened; }

	std::string WindowsMidi::error() const
	{
		std::lock_guard<std::mutex> lock(m_impl->mutex);
		return m_impl->problem;
	}

	int WindowsMidi::addPort(const char* name, const PortDevices&)
	{
		const auto index = m_impl->ports.size();
		if(index >= m_impl->portCount)
			return -1;
		m_impl->ports.push_back(std::make_shared<MidiUmpPort>(static_cast<uint8_t>(index)));
		m_impl->names.emplace_back(name);
		if(m_impl->ports.size() == m_impl->portCount)
			m_impl->start();
		return static_cast<int>(index);
	}

	std::string WindowsMidi::portListName(int index) const
	{
		if(!virtualPorts() || index < 0 || static_cast<size_t>(index) >= m_impl->names.size())
			return {};
		return m_impl->clientName + " " + m_impl->names[static_cast<size_t>(index)];
	}

	std::string WindowsMidi::describe() const
	{
		if(!virtualPorts())
			return "Windows MIDI: " + error() + ". Use NME direct or select devices in Settings.";
		return "Windows MIDI Services: " + portListName(0) + (m_impl->portCount == 2 ? " and " + portListName(1) : "");
	}

	void WindowsMidi::poll(std::vector<std::vector<uint8_t>>& perPort)
	{
		perPort.resize(m_impl->ports.size());
		if(virtualPorts())
			for(size_t i = 0; i < perPort.size(); ++i)
				m_impl->ports[i]->poll(perPort[i]);
	}

	void WindowsMidi::send(int index, const std::vector<uint8_t>& bytes)
	{
		if(!virtualPorts() || index < 0 || static_cast<size_t>(index) >= m_impl->ports.size() || bytes.empty())
			return;
		{
			std::lock_guard<std::mutex> lock(m_impl->mutex);
			auto& out = m_impl->outgoing[static_cast<size_t>(index)];
			if(out.size() + bytes.size() > 1024 * 1024)
			{
				m_impl->problem = "output backlog exceeded 1 MB";
				m_impl->opened = false;
				m_impl->stopping = true;
			}
			else
				out.insert(out.end(), bytes.begin(), bytes.end());
		}
		m_impl->wake.notify_one();
	}
}
