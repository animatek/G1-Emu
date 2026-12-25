#pragma once

// The scope: outputs 1/2 (or 3/4) as the emulator renders them, at 96 kHz, and up to four probes,
// each on any word of a DSP's memory, picked by module: "StrikeFold (5) out" is the cable cell that
// module's output writes, on the DSP its voice runs on (g1Lib/g1cells.h reads where from the OS).
// All are sampled at the same sample clock, so probes on different modules are in phase with each
// other; the outputs come out of the last DSP later than a probe's word is written, by a fixed
// number of samples per DSP (the links), and Align delays the probes by it so all six line up.
// Triggered on a rising crossing of any trace so a periodic wave stands still.
//
// It reads the DSPs' probes (g1Lib/g1probe.h), which it turns on while it is open and off when it
// closes: closed, it costs the emulator one atomic load per DSP and sample.

#include "g1Lib/g1cells.h"
#include "g1Lib/g1mc.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <map>
#include <vector>

namespace g1gui
{
	// What to show; the view's controls set it.
	struct ScopeSettings
	{
		static constexpr int Probes = 4;
		enum Trace { Out1, Out2, Probe1, Traces = Probe1 + Probes };
		std::array<bool, Traces> show{true, true, true, false, false, false};
		int outPair = 0;				// 0: outputs 1/2, 1: outputs 3/4
		int trigger = Out1;				// a Trace, or Traces for none (free running)
		bool triggerAtMid = true;		// the level: halfway between the trace's extremes, or 0
		int periods = 2;				// the window, in periods of the trigger trace; 0: msPerDiv
		float msPerDiv = 1.0f;			// ten divisions
		std::array<float, 2> gain{0, 0};	// outputs, probes: 0 = auto (a power of two that fits)
		bool align = true;				// the probes delayed to line up with the outputs
	};

	// Where a trace's samples come from: a DSP's probe frames, which channel, how many samples later
	// it is shown (Align), and the offset taken off.
	struct ScopeSource
	{
		const std::vector<g1::Probe::Frame>* frames = nullptr;
		int channel = 0;
		int delay = 0;
		int32_t dc = 0;
	};

	// One picture: what paint draws, and what the test looks at.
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

	// The traces lined up by block number (each shifted by its delay) over the blocks all of them have.
	ScopePicture makeScopePicture(const std::array<ScopeSource, ScopeSettings::Traces>& _src, const ScopeSettings& _s);

	// How many samples after a word on DSP _dsp is written its effect leaves the outputs (_out, the
	// last DSP): measured, constant (g1probetest checks it).
	int probeLatency(uint32_t _dsp, uint32_t _out);

	class ScopePlot : public juce::Component
	{
	public:
		void show(ScopePicture _p, const ScopeSettings& _s, std::array<juce::String, ScopeSettings::Traces> _names);
		void paint(juce::Graphics& _g) override;
	private:
		ScopePicture m_pic;
		ScopeSettings m_settings;
		std::array<juce::String, ScopeSettings::Traces> m_names;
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
		// Where probe _p (0-3) looks: a DSP, X or Y, an address.
		void setProbe(int _p, uint32_t _dsp, bool _y, uint32_t _address);
		// Probe _p on a module's output, by its label in the list ("OscA (1) out"). False if none.
		bool probeOutput(int _p, const juce::String& _label);
		ScopeSettings& settings() { return m_settings; }
		const ScopePicture& picture() const { return m_picture; }
		// The running patches' outputs, as the menus list them (read again twice a second).
		const std::vector<g1::CellOutput>& outputs() const { return m_outputs; }
		juce::StringArray outputLabels() const { return m_outputLabels; }
		void readOutputs();

	private:
		struct ProbeAt
		{
			uint32_t dsp = 0;
			bool y = false;
			uint32_t address = 0x0d;
			juce::String key;	// the module output it follows (outputKey), empty for an address
		};

		void timerCallback() override;
		void applyProbes();
		void updateCells();
		void syncControls();
		void fillModuleMenus();
		juce::String probeName(int _p) const;
		static juce::String outputKey(const g1::CellOutput& _o);
		juce::String outputLabel(const g1::CellOutput& _o) const;
		juce::String connectorName(uint8_t _type, uint8_t _output, uint8_t _outputs) const;

		int getNumRows() override { return 64; }
		void paintListBoxItem(int _row, juce::Graphics& _g, int _w, int _h, bool _selected) override;
		void listBoxItemClicked(int _row, const juce::MouseEvent&) override;

		g1::Microcontroller& m_mc;
		g1::CellMap m_cellMap;
		ScopeSettings m_settings;
		ScopePicture m_picture;
		std::array<ProbeAt, ScopeSettings::Probes> m_probes;
		int m_listProbe = 0;	// the probe the cell list shows and sets
		bool m_frozen = false;
		std::vector<std::vector<g1::Probe::Frame>> m_frames;	// per DSP, as last read
		std::vector<uint64_t> m_since;	// per DSP: its probe's frames before this were read with other sources

		std::vector<g1::CellOutput> m_outputs;
		juce::StringArray m_outputLabels;
		juce::String m_outputsSignature{"-"};	// not what an empty list gives, so the menus are filled once
		std::map<std::pair<int, int>, juce::String> m_cellNames;	// (dsp, cell + 64 if Y) -> labels, for the list
		std::map<int, std::vector<juce::String>> m_connectors;		// type -> its outputs' names (modules.xml)

		// The cells beside: the word now, and the extremes seen this second and the last.
		struct Cell { int32_t now = 0, lo = 0, hi = 0, prevLo = 0, prevHi = 0; uint32_t changes = 0, prevChanges = 0; bool seen = false; };
		std::array<Cell, 64> m_cells{};
		int m_ticks = 0;

		ScopePlot m_plot;
		std::array<juce::ToggleButton, 2> m_outShow;
		juce::ComboBox m_outPair, m_trigger, m_level, m_time, m_outGain, m_probeGain, m_listFor;
		juce::ToggleButton m_align{"Align probes to outputs"};
		juce::TextButton m_freeze{"Freeze"};
		struct ProbeRow
		{
			juce::ToggleButton show;
			juce::ComboBox module, dsp, area;
			juce::TextEditor address;
		};
		std::array<ProbeRow, ScopeSettings::Probes> m_rows;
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
