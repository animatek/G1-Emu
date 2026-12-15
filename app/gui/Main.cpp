// g1gui: the emulated G1 with its panel in a window.
//
//   g1gui [ROM] [FLASH]
//
// Without a ROM argument it looks for one: the settings file first, then the ROM folders
// (romfinder.h). With none anywhere it says what to put where and offers to open the folder or to
// pick a file, and starts as soon as it has one. The flash works like g1run (default
// the per-user G1-Emu data directory). Everything else (MIDI, JACK audio, G1_* variables) is
// the same as in g1run: EmuHost does it. What the window lets the user choose is in the settings
// window (Settings.h), the notice included.

#include "Panel.h"
#include "MicroPanel.h"

#include "Scope.h"
#include "Settings.h"
#include "KeyboardInput.h"

#include "romfinder.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdlib>

namespace g1gui
{
	// The panel's view of EmuHost: its preferences go to the settings file, and Settings shows the
	// settings on a card over the panel.
	class WindowHost : public PanelHost
	{
	public:
		explicit WindowHost(g1app::EmuHost& _host) : m_host(_host) {}
		g1::Microcontroller& mc() override { return m_host.mc(); }
		g1app::HostStats stats() override { return m_host.stats(); }
		bool extrasOpen() const override { return m_host.options().extrasOpen; }
		void setExtrasOpen(const bool _open) override { m_host.options().extrasOpen = _open; save(); }
		bool knobDisplays() const override { return m_host.options().knobDisplays; }
		void setKnobDisplays(const bool _on) override { m_host.options().knobDisplays = _on; save(); }
		bool knobFollowsPatch() const override { return m_host.options().knobFollowsPatch; }
		void setKnobFollowsPatch(const bool _on) override { m_host.options().knobFollowsPatch = _on; save(); }
		uint32_t randomExcluded() const override { return m_host.options().randomExclude; }
		void setRandomExcluded(const uint32_t _knobs) override { m_host.options().randomExclude = _knobs; save(); }
		bool tooltips() const override { return m_host.options().tooltips; }
		void setTooltips(const bool _on) override { m_host.options().tooltips = _on; save(); }
		bool presetsHideEmpty() const override { return m_host.options().presetsHideEmpty; }
		void setPresetsHideEmpty(const bool _on) override { m_host.options().presetsHideEmpty = _on; save(); }
		float panelScale() const override { return m_host.options().panelScale; }
		void setPanelScale(const float _scale) override { m_host.options().panelScale = _scale; }	// saved when the window closes
		juce::String settingsTooltip() const override { return "Audio driver, output level and raw MIDI"; }
		std::unique_ptr<juce::Component> createSettings() override { return std::make_unique<SettingsView>(m_host, [this] { restart(); }); }
		g1app::SynthSettingsLink& synthSettings() override { return m_host.synthSettings(); }
		g1app::PresetsLink& presets() override { return m_host.presets(); }
		bool lastController(int& _channel, int& _cc, uint32_t& _serial) override { return m_host.lastController(_channel, _cc, _serial); }
		bool selectedControllers() const override { return m_host.selectedControllers(); }
		void setSelectedControllers(const bool _on) override { m_host.setSelectedControllers(_on); save(); }
		bool octaveShift() const override { return m_host.octaveShift(); }
		void setOctaveShift(const bool _on) override { m_host.setOctaveShift(_on); save(); }
		g1app::MicroUpdate* microUpdate() override { return m_host.microUpdate(); }
		bool canRestart() const override { return true; }
		void restart() override { if(onRestart) onRestart(); }
		juce::String restartNote() const override
		{
			return "As switching it off and on: what is stored in its flash stays, what is in the slots and "
				"was not stored is lost. The MIDI ports stay open.";
		}
		bool canScope() const override { return true; }
		void openScope() override { if(onScope) onScope(); }
		std::function<void()> onRestart, onScope;
		void save() { m_host.options().save(g1app::EmuHost::defaultSettingsPath()); }
		// The master volume as it was left: put back before the panel reads it, kept when it closes.
		void restoreVolume()
		{
			if(const int v = m_host.options().masterVolume; v >= 0 && v <= 255)
				m_host.mc().setAdc(Panel::VolumeAdc, static_cast<uint8_t>(v));
		}
		void keepVolume() { m_host.options().masterVolume = m_host.mc().adc(Panel::VolumeAdc); }
	private:
		g1app::EmuHost& m_host;
	};

	// JUCE hands a desktop window's constrainer its bounds with the native frame around them; the
	// panel's proportions and the size limits are the client area's.
	class ClientConstrainer : public juce::ComponentBoundsConstrainer
	{
	public:
		explicit ClientConstrainer(juce::Component& _window) : m_window(_window) {}
		void checkBounds(juce::Rectangle<int>& _bounds, const juce::Rectangle<int>& _previous, const juce::Rectangle<int>& _limits,
			const bool _top, const bool _left, const bool _bottom, const bool _right) override
		{
			juce::BorderSize<int> frame;
			if(auto* peer = m_window.getPeer())
				if(const auto size = peer->getFrameSizeIfPresent())
					frame = *size;
			auto client = frame.subtractedFrom(_bounds);
			ComponentBoundsConstrainer::checkBounds(client, frame.subtractedFrom(_previous), frame.subtractedFrom(_limits), _top, _left, _bottom, _right);
			_bounds = frame.addedTo(client);
		}
	private:
		juce::Component& m_window;
	};

	class MainWindow : public juce::DocumentWindow
	{
	public:
		MainWindow(g1app::EmuHost& _host) : DocumentWindow("G1-Emu", juce::Colours::black, DocumentWindow::closeButton | DocumentWindow::minimiseButton), m_host(_host), m_panelHost(_host)
		{
			setUsingNativeTitleBar(true);
			m_panelHost.restoreVolume();
			// Later, on the message thread: the panel that asked is deleted by it.
			m_panelHost.onRestart = [this]
			{
				juce::MessageManager::callAsync([w = juce::Component::SafePointer<MainWindow>(this)] { if(w) w->restartG1(); });
			};
			m_panelHost.onScope = [this] { openScope(); };
			showPanel();
			setResizable(true, false);
			// The corner's grip, as the plugin has it: JUCE hides its own on a native title bar.
			m_grip = std::make_unique<juce::ResizableCornerComponent>(this, &m_constrainer);
			m_grip->setAlwaysOnTop(true);
			juce::Component::addAndMakeVisible(*m_grip);
			setConstrainer(&m_constrainer);
			centreWithSize(getWidth(), getHeight());
			m_titleBar = std::make_unique<NativeTitleBarTheme>(*this);	// before it shows, or it flashes light
			setVisible(true);
		}
		~MainWindow() override
		{
			m_scope.reset();	// its probes off while the G1 still runs
			setConstrainer(nullptr);
			m_panelHost.keepVolume();
			m_panelHost.save();	// the size and the volume it was left at
		}
		void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
		void resized() override
		{
			DocumentWindow::resized();
			if(m_grip)
				m_grip->setBounds(getWidth() - 18, getHeight() - 18, 18, 18);
		}
		ScopeWindow* scope() { return m_scope.get(); }

		// The scope, or to the front if it is open already.
		void openScope()
		{
			if(!m_scope)
				m_scope = std::make_unique<ScopeWindow>(m_host.mc(), [this]
				{
					// Later: the window that asks is deleted.
					juce::MessageManager::callAsync([w = juce::Component::SafePointer<MainWindow>(this)] { if(w) w->m_scope.reset(); });
				});
			m_scope->toFront(true);
		}

	private:
		// Any size, in the panel's proportions, which change with the extras drawer.
		void showPanel()
		{
			// The Micro Modular model has a box of its own: one size, taller with its extras tray open.
			if(m_host.mc().dspCount() == g1::g_microDsps)
			{
				auto* micro = new MicroPanel(m_panelHost);
				const auto fit = [this, micro]
				{
					const int h = micro->preferredHeight();
					m_constrainer.setSizeLimits(MicroPanel::Width, h, MicroPanel::Width, h);
					setContentComponentSize(MicroPanel::Width, h);
				};
				micro->onHeightChanged = fit;
				setContentOwned(micro, true);
				fit();
				return;
			}
			auto* view = new PanelView(m_panelHost);
			setContentOwned(view, true);
			view->applyLimits(m_constrainer);
			view->onAspectChanged = [this, view] { view->applyLimits(m_constrainer); };
		}

		// The panel holds on to the G1, so it goes first and a new one comes with the new G1.
		void restartG1()
		{
			m_panelHost.keepVolume();
			m_panelHost.save();
			m_scope.reset();	// it reads the G1 that goes
			clearContentComponent();
			std::string log;
			if(!m_host.restart(log))
			{
				juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "G1-Emu",
					"The G1 could not be restarted. Close G1-Emu and open it again.\n\n" + juce::String(log));
				return;
			}
			std::printf("restarted\n%s", log.c_str());
			std::fflush(stdout);
			showPanel();
		}

		g1app::EmuHost& m_host;
		WindowHost m_panelHost;
		ClientConstrainer m_constrainer{*this};
		std::unique_ptr<NativeTitleBarTheme> m_titleBar;	// light or dark, as Windows is
		std::unique_ptr<juce::ResizableCornerComponent> m_grip;
		std::unique_ptr<ScopeWindow> m_scope;	// the scope, while open
	};

	// The first component under _root that is a _T (named _name, if one is given), depth first.
	template<typename T> T* findNamed(juce::Component& _root, const juce::String& _name = {})
	{
		for(auto* c : _root.getChildren())
		{
			if(auto* t = dynamic_cast<T*>(c); t && (_name.isEmpty() || c->getName() == _name))
				return t;
			if(auto* t = findNamed<T>(*c, _name))
				return t;
		}
		return nullptr;
	}

	// G1_SNAPSHOTS=dir: pictures of the window, for a look at the GUI from somewhere else (a
	// phone, a pull request). Once the G1 has booted, the panel, the extras drawer, About at its
	// top and at its end, the Synth Settings and Presets pages, Load .pch's question, the panel again, the Emulator Settings card and the Scope window are saved as PNGs, each after clicking what
	// a user would click; then G1-Emu quits. With G1_AUDIO=no and G1_RAWMIDI=0 it touches no device.
	class Snapshots : private juce::Timer
	{
	public:
		Snapshots(juce::Component& _window, const juce::File& _dir) : m_window(_window), m_dir(_dir)
		{
			m_dir.createDirectory();
			startTimer(5000);	// the OS boots and its display shows something
		}
	private:
		void timerCallback() override
		{
			auto& w = m_window;
			// The page keys by their type: the status bar's gear is a "Settings" too.
			const auto click = [&](const juce::String& _name, juce::Component* _within = nullptr)
			{
				juce::Button* b = findNamed<PageButton>(_within ? *_within : w, _name);
				if(!b)
					b = findNamed<juce::Button>(_within ? *_within : w, _name);
				std::printf("snapshots: click \"%s\"%s\n", _name.toRawUTF8(), b ? "" : ": NOT FOUND");
				if(b)
					b->triggerClick();
			};
			// The Micro Modular's box: its picture, the Settings card from its button, and its Presets page.
			if(findNamed<MicroPanel>(w))
			{
				switch(m_step++)
				{
				case 0:
					save("1-micro-panel.png");
					if(auto* gear = findNamed<IconButton>(w, "Settings"))	// the gear, as on the G1
						gear->triggerClick();
					break;
				case 1: save("2-micro-settings.png"); click("Presets"); break;
				default:
					save("3-micro-presets.png");
					stopTimer();
					juce::JUCEApplication::getInstance()->systemRequestedQuit();
					return;
				}
				startTimer(1500);
				return;
			}
			auto* about = findNamed<AboutView>(w);
			auto* aboutText = about ? findNamed<juce::TextEditor>(*about) : nullptr;
			switch(m_step++)
			{
			case 0: save("1-panel.png"); click("Extras"); break;
			case 1: save("2-extras.png"); click("About"); break;
			case 2: save("3-about.png"); if(aboutText) aboutText->moveCaretToEnd(false); break;
			case 3: save("4-about-end.png"); if(about) click("Close", about); break;
			case 4: click("Settings"); break;
			case 5: save("5-synth-settings.png"); click("Presets"); break;
			case 6: break;	// the bank is read from the OS
			case 7:
				save("6-presets.png");
				// Load .pch's question, with a patch of the test bench (no file chooser here).
				if(auto* presets = findNamed<PresetsView>(w))
					presets->loadPch(juce::File(G1_SOURCE_DIR "/tools/patches/ClockTest.pch"));
				break;
			case 8: save("7-load-pch.png"); click("Cancel"); click("Presets"); break;
			case 9:
				save("8-back-to-panel.png");
				if(auto* gear = findNamed<IconButton>(w, "Settings"))
					gear->triggerClick();
				break;
			case 10:
				save("9-emulator-settings.png");
				if(auto* main = dynamic_cast<MainWindow*>(&w))
					main->openScope();
				break;
			case 11:
				if(auto* main = dynamic_cast<MainWindow*>(&w); main && main->scope())
					save("10-scope.png", main->scope());
				break;
			default:
				stopTimer();
				juce::JUCEApplication::getInstance()->systemRequestedQuit();
				return;
			}
			startTimer(1500);	// clicks are answered, slides and fades finish
		}
		void save(const char* _name, juce::ResizableWindow* _window = nullptr)
		{
			auto* content = (_window ? *_window : dynamic_cast<juce::ResizableWindow&>(m_window)).getContentComponent();
			const auto file = m_dir.getChildFile(_name);
			file.deleteFile();
			juce::FileOutputStream out(file);
			const bool ok = content && out.openedOk()
				&& juce::PNGImageFormat().writeImageToStream(content->createComponentSnapshot(content->getLocalBounds(), true, 1.0f), out);
			std::printf("snapshots: %s %s\n", file.getFullPathName().toRawUTF8(), ok ? "saved" : "NOT SAVED");
			std::fflush(stdout);
		}
		juce::Component& m_window;
		juce::File m_dir;
		int m_step = 0;
	};

	class App : public juce::JUCEApplication
	{
	public:
		const juce::String getApplicationName() override { return "G1-Emu"; }
		const juce::String getApplicationVersion() override { return "0.1"; }
		// One window at a time; G1_SNAPSHOTS beside one, as it touches no device (Snapshots).
		bool moreThanOneInstanceAllowed() override { return std::getenv("G1_SNAPSHOTS") != nullptr; }

		void initialise(const juce::String& _cmd) override
		{
			const auto args = juce::StringArray::fromTokens(_cmd, true);
			m_rom = args.isEmpty() ? juce::String() : args[0];
			m_flash = args.size() > 1 ? args[1] : juce::String();
			// No settings file means this is the first run on this machine: the notice is shown
			// once, and answering it writes the file, so it does not come back unless it is
			// turned on again in Settings.
			m_firstRun = !m_host.options().load(g1app::EmuHost::defaultSettingsPath());
			tryStart();
		}

		void shutdown() override
		{
			m_snapshots.reset();
			m_window.reset();
			KeyboardInput::get().close();	// before the G1 it plays into goes
			m_host.stop();	// saves the flash
		}

	private:
		// Starts the G1, or explains why it cannot. Not finding a ROM is the normal first run of
		// a fresh install, not an error: the user is offered the folder to put one in and a file
		// picker, and this is called again as soon as there is something to try.
		void tryStart()
		{
			std::string log;
			if(!m_host.start(m_rom.toStdString(), m_flash.toStdString(), log))
			{
				if(m_host.romProblem().empty())
					juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "G1-Emu",
						"Cannot start the emulated G1.\n\n" + juce::String(log));
				else
					askForRom();
				return;
			}
			std::printf("%s", log.c_str());
			std::fflush(stdout);	// the window has no console reading it as it goes
			// The keyboard chosen in Settings (#84); one not connected now is only kept as the choice.
			if(!m_host.options().keyboard.empty() && !KeyboardInput::get().open(m_host, m_host.options().keyboard))
				g1app::logEvent("keyboard: " + m_host.options().keyboard + ": " + KeyboardInput::get().problem());
			m_window = std::make_unique<MainWindow>(m_host);
			if(const char* dir = std::getenv("G1_SNAPSHOTS"))
			{
				m_snapshots = std::make_unique<Snapshots>(*m_window, juce::File(juce::String(dir)));
				return;
			}
			if(m_firstRun || m_host.options().showDisclaimer)
				showDisclaimer(m_firstRun);
		}

		// The ROM is the user's to provide and always will be, so this is the one screen a new
		// user is sure to meet. It has to say what is needed, where it goes, and take them there.
		void askForRom()
		{
			auto* w = new juce::AlertWindow("G1-Emu needs a ROM", m_host.romProblem(), juce::MessageBoxIconType::WarningIcon);
			w->addButton("Open the folder", 1);
			w->addButton("Choose a ROM file...", 2);
			w->addButton("Quit", 0, juce::KeyPress(juce::KeyPress::escapeKey));
			w->enterModalState(true, juce::ModalCallbackFunction::create([this](const int _result)
			{
				if(_result == 1)
				{
					const juce::File folder(g1app::publicRomFolder());
					(void)folder.createDirectory();
					folder.revealToUser();
					askForRom();		// it is still not started: ask again once they are back
				}
				else if(_result == 2)
					chooseRom();
				else
					juce::JUCEApplication::getInstance()->systemRequestedQuit();
			}), true);
		}

		void chooseRom()
		{
			m_chooser = std::make_unique<juce::FileChooser>("Choose the Nord Modular rack ROM",
				juce::File(g1app::publicRomFolder()), "*.bin;*.BIN");
			m_chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
				[this](const juce::FileChooser& _c)
			{
				const auto file = _c.getResult();
				if(file == juce::File())
				{
					askForRom();
					return;
				}
				// Remembered so the next run starts straight away, wherever the file lives.
				m_host.options().rom = file.getFullPathName().toStdString();
				m_host.options().save(g1app::EmuHost::defaultSettingsPath());
				m_rom = {};		// the settings carry it now; a bad one must not stop the search
				tryStart();
			});
		}

		// The notice, shown on the first run and afterwards only if Settings asks
		// for it. It is always readable there, so there is no "don't show this again" to tick:
		// closing it is enough, and the answer is written to the settings file.
		void showDisclaimer(const bool _firstRun)
		{
			auto* w = new juce::AlertWindow("Please read this first",
				juce::String(disclaimerText()) + "\n\nYou can read this again in Settings, which is also where "
				"to turn it back on at startup.", juce::MessageBoxIconType::InfoIcon, m_window.get());
			w->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey), juce::KeyPress(juce::KeyPress::escapeKey));
			w->enterModalState(true, juce::ModalCallbackFunction::create([this, _firstRun](int)
			{
				if(!_firstRun)
					return;
				m_host.options().showDisclaimer = false;
				m_host.options().save(g1app::EmuHost::defaultSettingsPath());
			}), true);
		}

		g1app::EmuHost m_host;
		std::unique_ptr<MainWindow> m_window;
		std::unique_ptr<Snapshots> m_snapshots;	// G1_SNAPSHOTS
		std::unique_ptr<juce::FileChooser> m_chooser;
		juce::String m_rom, m_flash;
		bool m_firstRun = false;
	};
}

START_JUCE_APPLICATION(g1gui::App)
