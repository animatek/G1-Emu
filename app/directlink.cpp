#include "directlink.h"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <winsock2.h>
#	include <ws2tcpip.h>
#	pragma comment(lib, "ws2_32.lib")
	using socklen_t = int;
	namespace
	{
		using Socket = SOCKET;
		bool invalid(long long _s) { return _s < 0 || static_cast<Socket>(_s) == INVALID_SOCKET; }
		void closeSocket(long long _s) { closesocket(static_cast<Socket>(_s)); }
		bool setNonBlocking(Socket _s) { u_long on = 1; return ioctlsocket(_s, FIONBIO, &on) == 0; }
		bool wouldBlock() { const int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
		bool initSockets()
		{
			static const bool ok = []
			{
				WSADATA data;
				return WSAStartup(MAKEWORD(2, 2), &data) == 0;
			}();
			return ok;
		}
		constexpr int kSendFlags = 0;
	}
#else
#	include <arpa/inet.h>
#	include <cerrno>
#	include <fcntl.h>
#	include <netinet/in.h>
#	include <netinet/tcp.h>
#	include <sys/socket.h>
#	include <unistd.h>
	namespace
	{
		using Socket = int;
		bool invalid(long long _s) { return _s < 0; }
		void closeSocket(long long _s) { ::close(static_cast<Socket>(_s)); }
		// Closed on exec too: an editor started by the plugin would inherit the port, and keep it taken after the plugin is gone.
		bool setNonBlocking(Socket _s) { const int f = fcntl(_s, F_GETFL, 0); fcntl(_s, F_SETFD, FD_CLOEXEC); return f >= 0 && fcntl(_s, F_SETFL, f | O_NONBLOCK) == 0; }
		bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
		bool initSockets() { return true; }
#	ifdef MSG_NOSIGNAL
		constexpr int kSendFlags = MSG_NOSIGNAL;   // an editor that went away is not a SIGPIPE
#	else
		constexpr int kSendFlags = 0;
#	endif
	}
#endif

namespace g1app
{
	// Even a full patch dump is much smaller. Neither a disconnected editor
	// nor one that stops reading should be able to stall the emulation loop.
	static constexpr size_t kMaxPending = 1024 * 1024;

	DirectLink::~DirectLink()
	{
		stop();
	}

	bool DirectLink::start(const std::string& _name, std::string& _error)
	{
		stop();
		if(!initSockets())
		{
			_error = "sockets are not available";
			return false;
		}

		for(int i = 0; i < kMaxInstances; ++i)
		{
			const auto s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			if(invalid(static_cast<long long>(s)))
			{
				_error = "could not create a socket";
				return false;
			}

			sockaddr_in addr {};
			addr.sin_family = AF_INET;
			addr.sin_port = htons(static_cast<uint16_t>(kBasePort + i));
			addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // this machine only, never the network

			// A port another instance is listening on has to refuse us, so that the next instance
			// takes the next port; a port left in TIME_WAIT by an emulator that just quit must not.
			// On POSIX SO_REUSEADDR does exactly that. On Windows it would let us steal a listening
			// port, so there it is SO_EXCLUSIVEADDRUSE, and TIME_WAIT does not block a bind anyway.
			const int one = 1;
#ifdef _WIN32
			::setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&one), sizeof(one));
#else
			::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#endif
			if(::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && ::listen(s, 1) == 0
				&& setNonBlocking(s))
			{
				m_listen = static_cast<long long>(s);
				m_port = kBasePort + i;
				m_name = _name;
				return true;
			}
			closeSocket(static_cast<long long>(s));
		}
		_error = "ports " + std::to_string(kBasePort) + "-" + std::to_string(kBasePort + kMaxInstances - 1)
			+ " are all taken";
		return false;
	}

	void DirectLink::stop()
	{
		closeClient();
		if(!invalid(m_listen))
			closeSocket(m_listen);
		m_listen = -1;
		m_port = 0;
	}

	void DirectLink::closeClient()
	{
		if(!invalid(m_client))
			closeSocket(m_client);
		m_client = -1;
		m_partial.clear();
		m_pending.clear();
		m_sent = 0;
	}

	void DirectLink::receive(const uint8_t* _data, size_t _size, std::vector<uint8_t>& _in)
	{
		for(size_t i = 0; i < _size; ++i)
		{
			const auto b = _data[i];
			if(b >= 0x80 && b < 0xf7)
				m_partial.clear();	// a fresh status abandons an unfinished message
			if(b == 0xf0 || (!m_partial.empty() && b < 0xf8))
			{
				if(m_partial.size() >= kMaxPending)
				{
					closeClient();
					return;
				}
				m_partial.push_back(b);
				if(b == 0xf7)
				{
					_in.insert(_in.end(), m_partial.begin(), m_partial.end());
					m_partial.clear();
				}
			}
			else
				_in.push_back(b);	// real-time statuses may interrupt SysEx
		}
	}

	void DirectLink::poll(std::vector<uint8_t>& _in)
	{
		if(invalid(m_listen))
			return;

		// The current editor first: if it has gone (an editor that only knocked to see who is
		// there closes at once), that has to be known before deciding about anyone waiting, or the
		// editor that comes right after it is turned away as a second one.
		if(!m_pending.empty())
			flush();
		if(!invalid(m_client))
		{
			uint8_t buf[4096];
			for(int batch = 0; batch < 16; ++batch)
			{
				const auto n = ::recv(static_cast<Socket>(m_client), reinterpret_cast<char*>(buf), sizeof(buf), 0);
				if(n > 0)
				{
					receive(buf, static_cast<size_t>(n), _in);
					if(invalid(m_client))
						break;
					continue;
				}
				if(n < 0 && wouldBlock())
					break;
				closeClient();   // the editor closed the link, or it broke
				break;
			}
		}

		// Someone knocking: the first editor stays, anyone after it is turned away.
		for(int attempt = 0; attempt < 4; ++attempt)
		{
			const auto c = ::accept(static_cast<Socket>(m_listen), nullptr, nullptr);
			if(invalid(static_cast<long long>(c)))
				break;
			if(!invalid(m_client) || !setNonBlocking(c))
			{
				closeSocket(static_cast<long long>(c));
				continue;
			}
			const int one = 1;
#if defined(SO_NOSIGPIPE) && !defined(MSG_NOSIGNAL)
			if(::setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)) != 0)
			{
				closeSocket(static_cast<long long>(c));
				continue;
			}
#endif
			::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
			m_client = static_cast<long long>(c);
			auto hello = "G1-Emu " + std::to_string(kProtocolVersion) + " " + m_name;
			if(!m_pcPortIds.empty())
			{
				hello += "\tpcport=";
				for(size_t i = 0; i < m_pcPortIds.size(); ++i)
					hello += (i ? "," : "") + m_pcPortIds[i];
			}
			if(!m_pcPortName.empty())
				hello += "\tpcname=" + m_pcPortName;
			hello += "\n";
			send(std::vector<uint8_t>(hello.begin(), hello.end()));
		}
	}

	void DirectLink::send(const std::vector<uint8_t>& _bytes)
	{
		if(invalid(m_client) || _bytes.empty())
			return;

		if(_bytes.size() > kMaxPending - (m_pending.size() - m_sent))
		{
			closeClient();
			return;
		}
		if(m_sent && m_pending.size() + _bytes.size() > kMaxPending)
		{
			m_pending.erase(m_pending.begin(), m_pending.begin() + static_cast<std::ptrdiff_t>(m_sent));
			m_sent = 0;
		}
		m_pending.insert(m_pending.end(), _bytes.begin(), _bytes.end());
		flush();
	}

	void DirectLink::flush()
	{
		// One non-blocking send. Retry the unsent tail on the next poll.
		const auto n = ::send(static_cast<Socket>(m_client), reinterpret_cast<const char*>(m_pending.data() + m_sent),
			static_cast<int>(m_pending.size() - m_sent), kSendFlags);
		if(n <= 0)
		{
			if(n == 0 || !wouldBlock())
				closeClient();
			return;
		}
		m_sent += static_cast<size_t>(n);
		if(m_sent == m_pending.size())
		{
			m_pending.clear();
			m_sent = 0;
		}
	}

	std::string DirectLink::describe() const
	{
		if(invalid(m_listen))
			return "direct link off";
		return "direct link on port " + std::to_string(m_port) + (editorConnected() ? " (editor connected)" : "");
	}
}
