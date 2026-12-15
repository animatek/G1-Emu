#pragma once

// The scope: outputs 1/2 (or 3/4) as the emulator renders them, at 96 kHz, and a probe on any word
// of a DSP's memory, most usefully a module's cable cell (X:$00-$3F of the DSP the voice runs on),
// which the module writes once a sample. Triggered on a rising crossing so a periodic wave stands
// still. It reads the DSPs' probes (g1Lib/g1probe.h), which it turns on while it is open and off
// when it closes: closed, it costs the emulator nothing but one atomic load per DSP and sample.
//
// What a cell holds is the OS's to decide (one per cable, per voice); the list beside the scope
// shows the cells of the probed DSP with how far each moves, so the one a module writes is easy to
// find with the module's own patch playing.

#include "g1Lib/g1mc.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <vector>

namespace g1gui
{
	// What to show; the view's controls set it.
	struct ScopeSettings
	{
		enum Trace { Out1, Out2, Probe, Traces };
		std::array<bool, Traces> show{true, true, true};
		int outPair = 0;				// 0: outputs 1/2, 1: outputs 3/4
		int trigger = Out1;				// a Trace, or Traces for none (free running)
		bool triggerAtMid = true;		// the level: halfway between the trace's extremes, or 0
		int periods = 2;				// the window, in periods of the trigger trace; 0: msPerDiv
		float msPerDiv = 1.0f;			// ten divisions
		std::array<float, 2> gain{0, 0};	// outputs, probe: 0 = auto (a power of two that fits)
	};

	// One picture, made from the probes' frames: what paint draws, and what the test looks at.
	struct ScopePicture
	{
		std::array<std::vector<float>, ScopeSettings::Traces> v;	// the window, full scale +-1
		std::array<bool, ScopeSettings::Traces> valid{};
		std::array<float, ScopeSettings::Traces> peak{};				// over the window
		std::array<float, 2> gain{1, 1};								// as used (auto resolved)
		float offset = 0;	// where the trigger fell between the first two samples (0..1)
		double hz = 0;		// from the trigger trace's crossings, 0 if none
		bool triggered = false;
		int samples = 0;	// the window
	};

	// _out: the output DSP's frames (channels 0/1 the outputs), _probe: the probed DSP's (channel 2
	// the probe), the same vector when it is the same DSP. Lined up by block number.
	ScopePicture makeScopePicture(const std::vector<g1::Probe::Frame>& _out, const std::vector<g1::Probe::Frame>& _probe, const ScopeSettings& _s);

	class ScopePlot : public juce::Component
	{
	public:
		void show(ScopePicture _p, const ScopeSettings& _s, const juce::String& _probeName);
		void paint(juce::Graphics& _g) override;
	private:
		ScopePicture m_pic;
		ScopeSettings m_settings;
		juce::String m_probeName;
	};

	class ScopeView : public juce::Component, private juce::Timer, private juce::ListBoxModel
	{
	public:
		explicit ScopeView(g1::Microcontroller& _mc);
		~ScopeView() override;	// the probes off
		void resized() override;
		void paint(juce::Graphics& _g) override;

		// Reads the probes and draws: the timer's, 30 times a second; public for the test.
		void refresh();
		// Where the probe looks: a DSP, X or Y, an address.
		void setProbe(uint32_t _dsp, bool _y, uint32_t _address);
		ScopeSettings& settings() { return m_settings; }
		const ScopePicture& picture() const { return m_picture; }

	private:
		void timerCallback() override;
		void applyProbes();
		void updateCells();
		void syncControls();
		juce::String probeName() const;

		int getNumRows() override { return 64; }
		void paintListBoxItem(int _row, juce::Graphics& _g, int _w, int _h, bool _selected) override;
		void listBoxItemClicked(int _row, const juce::MouseEvent&) override;

		g1::Microcontroller& m_mc;
		ScopeSettings m_settings;
		ScopePicture m_picture;
		uint32_t m_probeDsp = 0, m_probeAddress = 0x0d;
		bool m_probeY = false;
		bool m_frozen = false;
		std::vector<g1::Probe::Frame> m_out, m_probe;
		std::vector<uint64_t> m_since;	// per DSP: its probe's frames before this were read with other sources

		// The cells beside: the word now, and the extremes seen this second and the last.
		struct Cell { int32_t now = 0, lo = 0, hi = 0, prevLo = 0, prevHi = 0; uint32_t changes = 0, prevChanges = 0; bool seen = false; };
		std::array<Cell, 64> m_cells{};
		int m_cellTicks = 0;

		ScopePlot m_plot;
		std::array<juce::ToggleButton, ScopeSettings::Traces> m_showButtons;
		juce::ComboBox m_outPair, m_trigger, m_level, m_time, m_outGain, m_probeGain, m_dsp, m_area;
		juce::TextEditor m_address;
		juce::TextButton m_freeze{"Freeze"};
		juce::Label m_cellsTitle;
		juce::ListBox m_cellList{"cells", this};
	};

	// The scope in a window of its own, beside the panel. Closing it closes the scope.
	class ScopeWindow : public juce::DocumentWindow
	{
	public:
		ScopeWindow(g1::Microcontroller& _mc, std::function<void()> _onClose);
		void closeButtonPressed() override { if(m_onClose) m_onClose(); }
	private:
		std::function<void()> m_onClose;
	};
}
