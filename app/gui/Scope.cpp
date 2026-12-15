#include "Scope.h"

#include "engine.h"
#include "G1NmeData.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

namespace g1gui
{
	namespace
	{
		using Frame = g1::Probe::Frame;
		using S = ScopeSettings;
		constexpr double g_rate = 96000.0;			// one probe frame per sample
		constexpr float g_fullScale = 8388608.0f;	// a 24-bit word
		constexpr int g_frames = 1 << 15;			// read per picture: 0.34 s, enough for 4 periods at 12 Hz
		constexpr int g_cellsTicks = 3;				// the cells, every third picture (10 a second)
		constexpr int g_cellsWindow = 10;			// their extremes, over that many updates (1 s)
		constexpr int g_outputsTicks = 15;			// the patches' outputs, twice a second

		// From a word written in a DSP's sample routine to the same sample at the outputs: the output
		// DSP's own part (its routine writes the buffer the ESSI sends at the next sample clocks), and
		// a link per DSP in between: LinkLatency blocks, one more while the DMA writes the ring, and one
		// more for the receiving DSP's routine. Measured by g1probetest: 1 + 3 x 10 = 31 for DSP 0 of 4.
		constexpr int g_ownLatency = 1;

		const juce::Colour g_back(0xff101014), g_grid(0xff262630), g_axis(0xff3c3c4a), g_text(0xffe8e8f0), g_dim(0xff8a8a9a);
		const std::array<juce::Colour, S::Traces> g_colours{juce::Colour(0xffe8d04a), juce::Colour(0xff4ac8e8), juce::Colour(0xffe8609a),
			juce::Colour(0xffe8904a), juce::Colour(0xff7ad86a), juce::Colour(0xffb08af0)};

		constexpr std::array<int, 4> g_periodChoices{1, 2, 4, 8};
		constexpr std::array<float, 11> g_msChoices{0.01f, 0.02f, 0.05f, 0.1f, 0.2f, 0.5f, 1, 2, 5, 10, 20};

		// The frames from this one on follow each other block by block up to the newest.
		size_t contiguousFrom(const std::vector<Frame>& _f)
		{
			if(_f.empty())
				return 0;
			size_t i = _f.size() - 1;
			while(i > 0 && _f[i].block - _f[i - 1].block == 1)
				--i;
			return i;
		}

		float dbfs(const float _peak) { return _peak > 0 ? 20.0f * std::log10(_peak) : -200.0f; }

		float autoGain(const float _peak)
		{
			if(_peak <= 1.0f / g_fullScale)
				return 1;
			return std::clamp(std::exp2(std::floor(std::log2(0.9f / _peak))), 1.0f, 65536.0f);
		}

		int group(const int _t) { return _t < S::Probe1 ? 0 : 1; }

		juce::String hex2(const uint32_t _v) { return juce::String::toHexString(static_cast<int>(_v)).paddedLeft('0', 2).toUpperCase(); }
	}

	int probeLatency(const uint32_t _dsp, const uint32_t _out)
	{
		return g_ownLatency + static_cast<int>(g1::Dsp::LinkLatency + 2) * static_cast<int>(_out > _dsp ? _out - _dsp : 0);
	}

	ScopePicture makeScopePicture(const std::array<ScopeSource, S::Traces>& _src, const ScopeSettings& _s)
	{
		ScopePicture p;
		// Line all up by block number, relative to the newest block of any.
		bool any = false;
		uint32_t ref = 0;
		for(const auto& src : _src)
			if(src.frames && !src.frames->empty())
			{
				ref = src.frames->back().block;
				any = true;
				break;
			}
		if(!any)
			return p;
		const auto rel = [ref](const uint32_t _b) { return static_cast<int32_t>(_b - ref); };
		std::array<size_t, S::Traces> start{};
		std::array<bool, S::Traces> have{};
		int32_t first = INT32_MIN, last = INT32_MAX;
		for(int t = 0; t < S::Traces; ++t)
		{
			const auto& src = _src[static_cast<size_t>(t)];
			if(!src.frames || src.frames->empty())
				continue;
			have[t] = true;
			start[t] = contiguousFrom(*src.frames);
			first = std::max(first, rel((*src.frames)[start[t]].block) + src.delay);
			last = std::min(last, rel(src.frames->back().block) + src.delay);
		}
		const int len = last - first + 1;
		if(len < 4)
			return p;

		std::array<std::vector<float>, S::Traces> series;
		for(int t = 0; t < S::Traces; ++t)
		{
			if(!have[t])
				continue;
			const auto& src = _src[static_cast<size_t>(t)];
			const auto& f = *src.frames;
			const size_t base = start[t] + static_cast<size_t>(first - src.delay - rel(f[start[t]].block));
			series[t].resize(static_cast<size_t>(len));
			for(int i = 0; i < len; ++i)
				series[t][static_cast<size_t>(i)] = static_cast<float>(f[base + static_cast<size_t>(i)].v[src.channel] - src.dc) / g_fullScale;
		}

		// Rising crossings of the trigger trace, with hysteresis, each at its fraction of a sample.
		std::vector<double> crossings;
		if(_s.trigger < S::Traces && have[_s.trigger])
		{
			const auto& x = series[_s.trigger];
			const auto [lo, hi] = std::minmax_element(x.begin(), x.end());
			const float range = *hi - *lo;
			if(range > 4.0f / g_fullScale)
			{
				const float level = _s.triggerAtMid ? (*lo + *hi) * 0.5f : 0.0f;
				const float h = range * 0.05f;
				bool armed = false;
				for(int i = 1; i < len; ++i)
				{
					const float v = x[static_cast<size_t>(i)];
					if(v < level - h)
						armed = true;
					else if(armed && v >= level)
					{
						const float u = x[static_cast<size_t>(i - 1)];
						const double frac = v > u ? std::clamp(static_cast<double>(level - u) / static_cast<double>(v - u), 0.0, 1.0) : 1.0;
						crossings.push_back(i - 1 + frac);
						armed = false;
					}
				}
			}
		}
		double period = 0;
		if(crossings.size() >= 3)
		{
			std::vector<double> d;
			for(size_t k = crossings.size() - std::min<size_t>(crossings.size(), 9) + 1; k < crossings.size(); ++k)
				d.push_back(crossings[k] - crossings[k - 1]);
			std::nth_element(d.begin(), d.begin() + static_cast<long>(d.size() / 2), d.end());
			period = d[d.size() / 2];
			p.hz = g_rate / period;
		}

		int w = static_cast<int>(std::lround(_s.periods > 0 && period > 0 ? _s.periods * period : (_s.periods > 0 ? 0.01 : _s.msPerDiv * 0.01) * g_rate));
		w = std::clamp(w, 8, len - 2);
		int from = len - 1 - w;
		for(auto it = crossings.rbegin(); it != crossings.rend(); ++it)
		{
			const int s = static_cast<int>(std::floor(*it));
			if(s + w + 1 < len)
			{
				from = s;
				p.offset = static_cast<float>(*it - s);
				p.triggered = true;
				break;
			}
		}
		p.samples = w;
		std::array<float, 2> groupPeak{};
		for(int t = 0; t < S::Traces; ++t)
		{
			if(!have[t])
				continue;
			p.valid[t] = true;
			p.v[t].assign(series[t].begin() + from, series[t].begin() + from + w + 1);
			for(const float v : p.v[t])
				p.peak[t] = std::max(p.peak[t], std::abs(v));
			if(_s.show[static_cast<size_t>(t)])
				groupPeak[static_cast<size_t>(group(t))] = std::max(groupPeak[static_cast<size_t>(group(t))], p.peak[t]);
		}
		for(size_t g = 0; g < 2; ++g)
			p.gain[g] = _s.gain[g] > 0 ? _s.gain[g] : autoGain(groupPeak[g]);
		return p;
	}

	// ---- the plot

	void ScopePlot::show(ScopePicture _p, const ScopeSettings& _s, std::array<juce::String, S::Traces> _names)
	{
		m_pic = std::move(_p);
		m_settings = _s;
		m_names = std::move(_names);
		repaint();
	}

	void ScopePlot::paint(juce::Graphics& _g)
	{
		const auto area = getLocalBounds().toFloat();
		_g.fillAll(g_back);
		const float w = area.getWidth(), h = area.getHeight(), mid = h * 0.5f;
		for(int i = 1; i < 10; ++i)
		{
			_g.setColour(i == 5 ? g_axis : g_grid);
			_g.drawVerticalLine(juce::roundToInt(w * static_cast<float>(i) / 10.0f), 0, h);
		}
		for(int i = 1; i < 8; ++i)
		{
			_g.setColour(i == 4 ? g_axis : g_grid);
			_g.drawHorizontalLine(juce::roundToInt(h * static_cast<float>(i) / 8.0f), 0, w);
		}

		const auto& p = m_pic;
		const int n = p.samples;
		if(n > 0)
		{
			_g.saveState();
			_g.reduceClipRegion(getLocalBounds());
			for(int t = 0; t < S::Traces; ++t)
			{
				if(!p.valid[t] || !m_settings.show[static_cast<size_t>(t)])
					continue;
				const auto& v = p.v[t];
				const float gain = p.gain[static_cast<size_t>(group(t))];
				const auto y = [&](const float _v) { return mid - std::clamp(_v * gain, -1.05f, 1.05f) * (mid - 2.0f); };
				const auto x = [&](const float _i) { return (_i - p.offset) / static_cast<float>(n) * w; };
				_g.setColour(g_colours[static_cast<size_t>(t)]);
				if(static_cast<float>(v.size()) > w * 1.5f)
				{
					// More samples than pixels: each column from its lowest to its highest sample.
					const int cols = static_cast<int>(w);
					for(int c = 0; c < cols; ++c)
					{
						const auto i0 = static_cast<size_t>(std::clamp(static_cast<float>(c) / w * static_cast<float>(n) + p.offset, 0.0f, static_cast<float>(v.size() - 1)));
						const auto i1 = static_cast<size_t>(std::clamp(static_cast<float>(c + 1) / w * static_cast<float>(n) + p.offset, 0.0f, static_cast<float>(v.size() - 1)));
						float lo = v[i0], hi = v[i0];
						for(size_t i = i0; i <= i1; ++i)
						{
							lo = std::min(lo, v[i]);
							hi = std::max(hi, v[i]);
						}
						_g.drawVerticalLine(c, y(hi) - 0.5f, y(lo) + 1.0f);
					}
				}
				else
				{
					juce::Path path;
					path.startNewSubPath(x(0), y(v[0]));
					for(size_t i = 1; i < v.size(); ++i)
						path.lineTo(x(static_cast<float>(i)), y(v[i]));
					_g.strokePath(path, juce::PathStrokeType(1.5f));
				}
			}
			_g.restoreState();
		}

		// What is shown, at the top left; the time base and the trigger at the bottom.
		_g.setFont(juce::FontOptions(13.0f));
		int line = 0;
		for(int t = 0; t < S::Traces; ++t)
		{
			if(!m_settings.show[static_cast<size_t>(t)])
				continue;
			const auto g = static_cast<size_t>(group(t));
			juce::String s = m_names[static_cast<size_t>(t)];
			if(p.valid[t] && p.peak[t] <= 0)
				s << "   silent";
			else if(p.valid[t])
				s << "   peak " << juce::String(dbfs(p.peak[t]), 1) << " dBFS (" << juce::String(p.peak[t], 5) << ")   x" << juce::String(static_cast<int>(p.gain[g]))
				  << (m_settings.gain[g] > 0 ? "" : " auto");
			else
				s << "   -";
			_g.setColour(g_colours[static_cast<size_t>(t)]);
			_g.drawText(s, 8, 6 + 16 * line++, getWidth() - 16, 16, juce::Justification::centredLeft);
		}
		juce::String bottom;
		if(n > 0)
			bottom << juce::String(static_cast<double>(n) / g_rate * 100.0, 3) << " ms/div";
		if(p.hz > 0)
			bottom << "    " << juce::String(p.hz, p.hz < 100 ? 3 : 2) << " Hz";
		if(m_settings.trigger >= S::Traces)
			bottom << "    free running";
		else
			bottom << "    trigger " << m_names[static_cast<size_t>(m_settings.trigger)] << (m_settings.triggerAtMid ? " at mid" : " at 0")
				   << (p.triggered ? "" : " (none: free running)");
		bottom << (m_settings.align ? "    probes aligned to the outputs" : "    probes as written (ahead of the outputs)");
		_g.setColour(g_dim);
		_g.drawText(bottom, 8, getHeight() - 22, getWidth() - 16, 16, juce::Justification::centredLeft);
	}

	// ---- the view

	ScopeView::ScopeView(g1::Microcontroller& _mc) : m_mc(_mc), m_cellMap(_mc), m_frames(_mc.dspCount()), m_since(_mc.dspCount(), 0)
	{
		// The outputs' names by type: NME's module descriptions, built in, and G1_MODULES_XML's on top.
		const auto addDescriptions = [this](const juce::String& _xml)
		{
			const auto doc = juce::XmlDocument::parse(_xml);
			if(!doc)
				return;
			std::vector<const juce::XmlElement*> modules;
			const std::function<void(const juce::XmlElement&)> find = [&](const juce::XmlElement& _e)
			{
				for(auto* c : _e.getChildIterator())
				{
					if(c->hasTagName("module") && c->hasAttribute("index") && c->hasAttribute("name"))
						modules.push_back(c);
					else
						find(*c);
				}
			};
			find(*doc);
			for(const auto* m : modules)
				{
					std::vector<juce::String> outs;
					for(auto* c : m->getChildWithTagNameIterator("connector"))
						if(c->getStringAttribute("type") == "output")
						{
							const int i = c->getIntAttribute("index");
							if(i >= 0 && i < 64)
							{
								outs.resize(std::max(outs.size(), static_cast<size_t>(i + 1)));
								outs[static_cast<size_t>(i)] = c->getStringAttribute("name");
							}
						}
					m_connectors[m->getIntAttribute("index", -1)] = outs;
				}
		};
		addDescriptions(juce::String::fromUTF8(G1NmeData::modules_xml, G1NmeData::modules_xmlSize));
		if(const char* extra = std::getenv("G1_MODULES_XML"))
			addDescriptions(juce::File::getCurrentWorkingDirectory().getChildFile(extra).loadFileAsString());

		addAndMakeVisible(m_plot);
		for(size_t t = 0; t < 2; ++t)
		{
			auto& b = m_outShow[t];
			b.setColour(juce::ToggleButton::textColourId, g_colours[t]);
			b.setColour(juce::ToggleButton::tickColourId, g_colours[t]);
			b.setToggleState(m_settings.show[t], juce::dontSendNotification);
			b.onClick = [this, t] { m_settings.show[t] = m_outShow[t].getToggleState(); };
			addAndMakeVisible(b);
		}

		m_outPair.addItem("Outputs 1/2", 1);
		m_outPair.addItem("Outputs 3/4", 2);
		m_outPair.onChange = [this] { m_settings.outPair = m_outPair.getSelectedId() - 1; applyProbes(); syncControls(); };
		m_outPair.setTooltip("Which pair of outputs the yellow and blue traces show");

		m_trigger.onChange = [this] { m_settings.trigger = m_trigger.getSelectedId() - 1; };
		m_trigger.setTooltip("The trace whose rising crossing starts the picture, so a periodic wave stands still");
		m_level.addItem("At mid", 1);
		m_level.addItem("At 0", 2);
		m_level.onChange = [this] { m_settings.triggerAtMid = m_level.getSelectedId() == 1; };
		m_level.setTooltip("The trigger level: halfway between the trace's lowest and highest, or zero");

		for(size_t i = 0; i < g_periodChoices.size(); ++i)
			m_time.addItem(juce::String(g_periodChoices[i]) + (g_periodChoices[i] == 1 ? " period" : " periods"), static_cast<int>(1 + i));
		for(size_t i = 0; i < g_msChoices.size(); ++i)
			m_time.addItem(juce::String(g_msChoices[i]) + " ms/div", static_cast<int>(100 + i));
		m_time.onChange = [this]
		{
			const int id = m_time.getSelectedId();
			if(id < 100)
				m_settings.periods = g_periodChoices[static_cast<size_t>(id - 1)];
			else
			{
				m_settings.periods = 0;
				m_settings.msPerDiv = g_msChoices[static_cast<size_t>(id - 100)];
			}
		};
		m_time.setTooltip("The time base: periods of the trigger trace, or a fixed time per division (ten across)");

		for(auto* box : {&m_outGain, &m_probeGain})
		{
			const bool out = box == &m_outGain;
			box->addItem(out ? "Out gain auto" : "Probe gain auto", 1);
			for(int k = 0; k <= 12; ++k)
				box->addItem((out ? "Out x" : "Probe x") + juce::String(1 << k), 2 + k);
			box->onChange = [this, box, out]
			{
				const int id = box->getSelectedId();
				m_settings.gain[out ? 0 : 1] = id <= 1 ? 0.0f : static_cast<float>(1 << (id - 2));
			};
			box->setTooltip(out ? "The outputs' gain: full height is a full-scale word divided by it. Auto takes the power of two that fits"
				: "The probes' gain, one for all four so they compare: full height is a full-scale word divided by it");
		}

		m_align.setToggleState(m_settings.align, juce::dontSendNotification);
		m_align.setColour(juce::ToggleButton::textColourId, g_text);
		m_align.setTooltip("Delay each probe by the samples its DSP is ahead of the outputs (the links between the DSPs), "
			"so probes and outputs line up. The probes are always in phase with each other");
		m_align.onClick = [this] { m_settings.align = m_align.getToggleState(); };

		m_freeze.setClickingTogglesState(true);
		m_freeze.setTooltip("Hold the picture");
		m_freeze.onClick = [this] { m_frozen = m_freeze.getToggleState(); };

		for(int p = 0; p < S::Probes; ++p)
		{
			auto& r = m_rows[static_cast<size_t>(p)];
			const auto colour = g_colours[static_cast<size_t>(S::Probe1 + p)];
			r.show.setButtonText("P" + juce::String(p + 1));
			r.show.setColour(juce::ToggleButton::textColourId, colour);
			r.show.setColour(juce::ToggleButton::tickColourId, colour);
			r.show.setToggleState(m_settings.show[static_cast<size_t>(S::Probe1 + p)], juce::dontSendNotification);
			r.show.onClick = [this, p]
			{
				m_settings.show[static_cast<size_t>(S::Probe1 + p)] = m_rows[static_cast<size_t>(p)].show.getToggleState();
				applyProbes();
			};
			r.module.setTooltip("A module's output in the running patches: its name and number in the patch, the output, and the voice");
			r.module.setTextWhenNothingSelected("Pick a module output");
			r.module.onChange = [this, p]
			{
				const int id = m_rows[static_cast<size_t>(p)].module.getSelectedId();
				if(id >= 2 && id - 2 < static_cast<int>(m_outputs.size()))
				{
					const auto& o = m_outputs[static_cast<size_t>(id - 2)];
					auto& at = m_probes[static_cast<size_t>(p)];
					at = {o.dsp, o.y, o.address, outputKey(o)};
					m_listProbe = p;
					applyProbes();
					syncControls();
				}
			};
			for(uint32_t d = 0; d < m_mc.dspCount(); ++d)
				r.dsp.addItem("DSP " + juce::String(d), static_cast<int>(1 + d));
			r.dsp.onChange = [this, p]
			{
				const auto& at = m_probes[static_cast<size_t>(p)];
				setProbe(p, static_cast<uint32_t>(m_rows[static_cast<size_t>(p)].dsp.getSelectedId() - 1), at.y, at.address);
			};
			r.dsp.setTooltip("The DSP the probe reads: the voices fill DSP 0 first");
			r.area.addItem("X", 1);
			r.area.addItem("Y", 2);
			r.area.onChange = [this, p]
			{
				const auto& at = m_probes[static_cast<size_t>(p)];
				setProbe(p, at.dsp, m_rows[static_cast<size_t>(p)].area.getSelectedId() == 2, at.address);
			};
			r.area.setTooltip("X: the cable cells (X:$00-$3F) and the audio modules' parameters; Y: their state");
			r.address.setTooltip("The address the probe reads, in hex, for a word that is not a module's output");
			r.address.setInputRestrictions(6, "0123456789abcdefABCDEF$x");
			const auto takeAddress = [this, p]
			{
				const auto t = m_rows[static_cast<size_t>(p)].address.getText().trim().removeCharacters("$xX");
				const auto& at = m_probes[static_cast<size_t>(p)];
				if(t.isNotEmpty() && static_cast<uint32_t>(t.getHexValue32()) != at.address)
					setProbe(p, at.dsp, at.y, static_cast<uint32_t>(t.getHexValue32()));
				else
					syncControls();
			};
			r.address.onReturnKey = takeAddress;
			r.address.onFocusLost = takeAddress;
			for(auto* c : std::initializer_list<juce::Component*>{&r.show, &r.module, &r.dsp, &r.area, &r.address})
				addAndMakeVisible(*c);
		}

		for(int p = 0; p < S::Probes; ++p)
			m_listFor.addItem("List for P" + juce::String(p + 1), p + 1);
		m_listFor.onChange = [this] { m_listProbe = m_listFor.getSelectedId() - 1; m_cells = {}; syncControls(); };
		m_listFor.setTooltip("Which probe the list shows the DSP of, and sets when a cell is clicked");
		m_cellsTitle.setColour(juce::Label::textColourId, g_text);
		m_cellsTitle.setFont(juce::FontOptions(13.0f));
		m_cellList.setRowHeight(15);
		m_cellList.setColour(juce::ListBox::backgroundColourId, g_back);
		m_cellList.setTooltip("The DSP's first 64 words now, named where a module's output writes them, with how far each moved in the last second (bright: it moves). Click one to probe it");

		for(auto* c : std::initializer_list<juce::Component*>{&m_outPair, &m_trigger, &m_level, &m_time, &m_outGain, &m_probeGain, &m_align, &m_freeze, &m_listFor, &m_cellsTitle, &m_cellList})
			addAndMakeVisible(*c);

		readOutputs();
		// The first output of the patch, for a start.
		if(!m_outputs.empty())
		{
			const auto& o = m_outputs.front();
			m_probes[0] = {o.dsp, o.y, o.address, outputKey(o)};
		}
		applyProbes();
		syncControls();
		setSize(1180, 600);
		startTimerHz(30);
	}

	ScopeView::~ScopeView()
	{
		stopTimer();
		for(uint32_t d = 0; d < m_mc.dspCount(); ++d)
			if(m_mc.getDsp(d).hasProbe())
				m_mc.getDsp(d).probe().off();
	}

	juce::String ScopeView::outputKey(const g1::CellOutput& _o)
	{
		return juce::String(static_cast<int>(_o.slot)) + "/" + juce::String(static_cast<int>(_o.section)) + "/" + juce::String(static_cast<int>(_o.module))
			+ "/" + juce::String(static_cast<int>(_o.output)) + "/" + juce::String(static_cast<int>(_o.voice));
	}

	juce::String ScopeView::connectorName(const uint8_t _type, const uint8_t _output, const uint8_t _outputs) const
	{
		if(const auto it = m_connectors.find(_type); it != m_connectors.end() && _output < it->second.size() && it->second[_output].isNotEmpty()
			&& it->second.size() == _outputs)
			return it->second[_output];
		return _outputs == 1 ? juce::String("out") : "out " + juce::String(_output + 1);
	}

	juce::String ScopeView::outputLabel(const g1::CellOutput& _o) const
	{
		bool slots = false;
		for(const auto& o : m_outputs)
			slots = slots || o.slot != m_outputs.front().slot;
		juce::String s;
		if(slots)
			s << juce::String::charToString(static_cast<juce::juce_wchar>('A' + _o.slot)) << ": ";
		if(_o.section == 0)
			s << "Common ";
		s << (_o.name.empty() ? "type " + juce::String(static_cast<int>(_o.type)) : juce::String(_o.name)) << " (" << static_cast<int>(_o.module) << ") " << connectorName(_o.type, _o.output, _o.outputs);
		if(_o.voices > 1)
			s << "  v" << static_cast<int>(_o.voice + 1);
		return s;
	}

	// The running patches' outputs, and the menus and the list's names when they changed.
	void ScopeView::readOutputs()
	{
		auto outputs = m_cellMap.read();
		juce::String sig;
		for(const auto& o : outputs)
			sig << outputKey(o) << ":" << juce::String(o.name) << ":" << static_cast<int>(o.type) << ":" << static_cast<int>(o.dsp) << ":" << (o.y ? 64 + o.address : static_cast<int>(o.address)) << ";";
		if(sig == m_outputsSignature)
			return;
		m_outputsSignature = sig;
		m_outputs = std::move(outputs);
		m_outputLabels.clear();
		m_cellNames.clear();
		for(const auto& o : m_outputs)
		{
			const auto label = outputLabel(o);
			m_outputLabels.add(label);
			auto& n = m_cellNames[{o.dsp, o.address + (o.y ? 64 : 0)}];
			n = n.isEmpty() ? label : n + ", " + label;
		}
		// A probe on a module output follows it to wherever the new patch has put it.
		bool moved = false;
		for(auto& at : m_probes)
		{
			if(at.key.isEmpty())
				continue;
			const auto it = std::find_if(m_outputs.begin(), m_outputs.end(), [&](const g1::CellOutput& _o) { return outputKey(_o) == at.key; });
			if(it == m_outputs.end())
				continue;
			if(it->dsp != at.dsp || it->y != at.y || it->address != at.address)
			{
				at.dsp = it->dsp;
				at.y = it->y;
				at.address = it->address;
				moved = true;
			}
		}
		fillModuleMenus();
		if(moved)
			applyProbes();
		syncControls();
	}

	void ScopeView::fillModuleMenus()
	{
		for(auto& r : m_rows)
		{
			r.module.clear(juce::dontSendNotification);
			r.module.addItem("Address (as typed)", 1);
			for(int i = 0; i < m_outputLabels.size(); ++i)
				r.module.addItem(m_outputLabels[i], 2 + i);
		}
	}

	bool ScopeView::probeOutput(const int _p, const juce::String& _label)
	{
		const int i = m_outputLabels.indexOf(_label);
		if(i < 0 || _p < 0 || _p >= S::Probes)
			return false;
		const auto& o = m_outputs[static_cast<size_t>(i)];
		m_probes[static_cast<size_t>(_p)] = {o.dsp, o.y, o.address, outputKey(o)};
		m_settings.show[static_cast<size_t>(S::Probe1 + _p)] = true;
		applyProbes();
		syncControls();
		return true;
	}

	juce::String ScopeView::probeName(const int _p) const
	{
		const auto& at = m_probes[static_cast<size_t>(_p)];
		const juce::String where = "DSP " + juce::String(at.dsp) + (at.y ? " Y:$" : " X:$") + hex2(at.address);
		if(at.key.isNotEmpty())
			for(size_t i = 0; i < m_outputs.size(); ++i)
				if(outputKey(m_outputs[i]) == at.key)
					return "P" + juce::String(_p + 1) + " " + m_outputLabels[static_cast<int>(i)] + "  (" + where + ")";
		return "P" + juce::String(_p + 1) + " " + where;
	}

	void ScopeView::syncControls()
	{
		m_outPair.setSelectedId(m_settings.outPair + 1, juce::dontSendNotification);
		m_outShow[0].setButtonText("Out " + juce::String(m_settings.outPair * 2 + 1));
		m_outShow[1].setButtonText("Out " + juce::String(m_settings.outPair * 2 + 2));
		m_trigger.clear(juce::dontSendNotification);
		m_trigger.addItem("Trigger Out " + juce::String(m_settings.outPair * 2 + 1), 1);
		m_trigger.addItem("Trigger Out " + juce::String(m_settings.outPair * 2 + 2), 2);
		for(int p = 0; p < S::Probes; ++p)
			m_trigger.addItem("Trigger P" + juce::String(p + 1), S::Probe1 + p + 1);
		m_trigger.addItem("Free running", S::Traces + 1);
		m_trigger.setSelectedId(m_settings.trigger + 1, juce::dontSendNotification);
		m_level.setSelectedId(m_settings.triggerAtMid ? 1 : 2, juce::dontSendNotification);
		if(m_settings.periods > 0)
			m_time.setSelectedId(static_cast<int>(1 + (std::find(g_periodChoices.begin(), g_periodChoices.end(), m_settings.periods) - g_periodChoices.begin())), juce::dontSendNotification);
		else
			m_time.setSelectedId(static_cast<int>(100 + (std::find(g_msChoices.begin(), g_msChoices.end(), m_settings.msPerDiv) - g_msChoices.begin())), juce::dontSendNotification);
		const auto gainId = [](const float _g) { return _g <= 0 ? 1 : 2 + static_cast<int>(std::lround(std::log2(_g))); };
		m_outGain.setSelectedId(gainId(m_settings.gain[0]), juce::dontSendNotification);
		m_probeGain.setSelectedId(gainId(m_settings.gain[1]), juce::dontSendNotification);
		m_align.setToggleState(m_settings.align, juce::dontSendNotification);
		for(int p = 0; p < S::Probes; ++p)
		{
			auto& r = m_rows[static_cast<size_t>(p)];
			const auto& at = m_probes[static_cast<size_t>(p)];
			r.show.setToggleState(m_settings.show[static_cast<size_t>(S::Probe1 + p)], juce::dontSendNotification);
			int id = 1;
			for(size_t i = 0; i < m_outputs.size() && at.key.isNotEmpty(); ++i)
				if(outputKey(m_outputs[i]) == at.key)
					id = static_cast<int>(2 + i);
			r.module.setSelectedId(id, juce::dontSendNotification);
			r.dsp.setSelectedId(static_cast<int>(at.dsp + 1), juce::dontSendNotification);
			r.area.setSelectedId(at.y ? 2 : 1, juce::dontSendNotification);
			r.address.setText("$" + hex2(at.address), false);
		}
		m_listFor.setSelectedId(m_listProbe + 1, juce::dontSendNotification);
		const auto& lp = m_probes[static_cast<size_t>(m_listProbe)];
		m_cellsTitle.setText("DSP " + juce::String(lp.dsp) + (lp.y ? "  Y:$00-$3F" : "  X:$00-$3F (cable cells)"), juce::dontSendNotification);
		m_cellList.repaint();
	}

	void ScopeView::setProbe(const int _p, const uint32_t _dsp, const bool _y, const uint32_t _address)
	{
		if(_p < 0 || _p >= S::Probes)
			return;
		auto& at = m_probes[static_cast<size_t>(_p)];
		if(_p == m_listProbe && (_dsp != at.dsp || _y != at.y))
			m_cells = {};
		at.dsp = std::min(_dsp, m_mc.dspCount() - 1);
		at.y = _y;
		at.address = std::min<uint32_t>(_address, 0xffff);
		at.key.clear();
		// An address that is a module's output is named as one.
		for(const auto& o : m_outputs)
			if(o.dsp == at.dsp && o.y == at.y && o.address == at.address)
			{
				at.key = outputKey(o);
				break;
			}
		applyProbes();
		syncControls();
	}

	// The output DSP's channels 0/1 read the outputs; channel 2 + p of probe p's DSP reads probe p.
	void ScopeView::applyProbes()
	{
		const auto outDsp = m_mc.outputDsp().index();
		for(uint32_t d = 0; d < m_mc.dspCount(); ++d)
		{
			auto& dsp = m_mc.getDsp(d);
			std::array<g1::Probe::Source, g1::Probe::Channels> want{};
			bool any = false;
			if(d == outDsp)
			{
				want[0] = {g1::Probe::Kind::Output, static_cast<uint32_t>(m_settings.outPair * 2)};
				want[1] = {g1::Probe::Kind::Output, static_cast<uint32_t>(m_settings.outPair * 2 + 1)};
				any = true;
			}
			for(int p = 0; p < S::Probes; ++p)
			{
				const auto& at = m_probes[static_cast<size_t>(p)];
				if(at.dsp == d && m_settings.show[static_cast<size_t>(S::Probe1 + p)])
				{
					want[static_cast<size_t>(2 + p)] = {at.y ? g1::Probe::Kind::Y : g1::Probe::Kind::X, at.address};
					any = true;
				}
			}
			if(!any)
			{
				if(dsp.hasProbe())
					dsp.probe().off();
				continue;
			}
			auto& probe = dsp.probe();
			bool changed = false;
			for(uint32_t c = 0; c < g1::Probe::Channels; ++c)
				changed = changed || !(probe.source(c) == want[c]);
			if(!changed)
				continue;
			for(uint32_t c = 0; c < g1::Probe::Channels; ++c)
				probe.set(c, want[c]);
			m_since[d] = probe.written();
		}
	}

	void ScopeView::refresh()
	{
		++m_ticks;
		if(m_ticks % g_outputsTicks == 1)
			readOutputs();
		if(m_ticks % g_cellsTicks == 0)
			updateCells();
		if(m_frozen)
			return;
		const auto outDsp = m_mc.outputDsp().index();
		std::array<ScopeSource, S::Traces> src{};
		std::set<uint32_t> read;
		const auto frames = [&](const uint32_t _d) -> const std::vector<Frame>*
		{
			auto& f = m_frames[_d];
			if(read.insert(_d).second)
			{
				// Not the frames read with the sources before the last change.
				auto& probe = m_mc.getDsp(_d).probe();
				f.resize(static_cast<size_t>(std::min<uint64_t>(g_frames, probe.written() - m_since[_d])));
				f.resize(probe.newest(f.data(), f.size()));
			}
			return &f;
		};
		for(int t = 0; t < 2; ++t)
			src[static_cast<size_t>(t)] = {frames(outDsp), t, 0, g1app::Engine::OutputDc};	// the outputs less the last DSP's offset, as the audio gets them
		for(int p = 0; p < S::Probes; ++p)
		{
			const auto& at = m_probes[static_cast<size_t>(p)];
			if(!m_settings.show[static_cast<size_t>(S::Probe1 + p)])
				continue;
			src[static_cast<size_t>(S::Probe1 + p)] = {frames(at.dsp), 2 + p, m_settings.align ? probeLatency(at.dsp, outDsp) : 0, 0};
		}
		m_picture = makeScopePicture(src, m_settings);
		std::array<juce::String, S::Traces> names;
		names[0] = "Out " + juce::String(m_settings.outPair * 2 + 1);
		names[1] = "Out " + juce::String(m_settings.outPair * 2 + 2);
		for(int p = 0; p < S::Probes; ++p)
			names[static_cast<size_t>(S::Probe1 + p)] = probeName(p);
		m_plot.show(m_picture, m_settings, names);
	}

	void ScopeView::timerCallback() { refresh(); }

	// The listed DSP's words $00-$3F, read between samples from this thread: a view, nothing more.
	void ScopeView::updateCells()
	{
		const auto& lp = m_probes[static_cast<size_t>(m_listProbe)];
		auto& mem = m_mc.getDsp(lp.dsp).dsp().memory();
		const auto area = lp.y ? dsp56k::MemArea_Y : dsp56k::MemArea_X;
		const bool roll = (m_ticks / g_cellsTicks) % g_cellsWindow == 0;
		for(uint32_t a = 0; a < 64; ++a)
		{
			auto& c = m_cells[a];
			const int32_t v = g1::Probe::s24(mem.get(area, a));
			if(!c.seen || roll)
			{
				if(c.seen)
				{
					c.prevLo = c.lo;
					c.prevHi = c.hi;
					c.prevChanges = c.changes;
				}
				else
					c.prevLo = c.prevHi = v;
				c.lo = c.hi = v;
				c.changes = 0;
				c.seen = true;
			}
			if(v != c.now)
				++c.changes;
			c.now = v;
			c.lo = std::min(c.lo, v);
			c.hi = std::max(c.hi, v);
		}
		m_cellList.repaint();
	}

	void ScopeView::paintListBoxItem(const int _row, juce::Graphics& _g, const int _w, const int _h, bool)
	{
		const auto& c = m_cells[static_cast<size_t>(_row)];
		const auto& lp = m_probes[static_cast<size_t>(m_listProbe)];
		const bool selected = static_cast<uint32_t>(_row) == lp.address;
		if(selected)
			_g.fillAll(g_colours[static_cast<size_t>(S::Probe1 + m_listProbe)].withAlpha(0.3f));
		const int32_t lo = std::min(c.lo, c.prevLo), hi = std::max(c.hi, c.prevHi);
		const bool moves = c.changes + c.prevChanges > 0;
		// The range it moved over, on +-0.5 (a stock oscillator peaks at 0.25), as a bar behind the name.
		const float x0 = 36.0f, bw = static_cast<float>(_w) - x0 - 66.0f;
		const auto bx = [&](const int32_t _v) { return x0 + bw * (0.5f + std::clamp(static_cast<float>(_v) / g_fullScale, -0.5f, 0.5f)); };
		_g.setColour(g_grid);
		_g.drawVerticalLine(juce::roundToInt(x0 + bw * 0.5f), 2.0f, static_cast<float>(_h - 2));
		if(c.seen)
		{
			_g.setColour((moves ? g_colours[static_cast<size_t>(S::Probe1 + m_listProbe)] : g_dim).withAlpha(moves ? 0.45f : 0.3f));
			_g.fillRect(juce::Rectangle<float>(bx(lo), 3.0f, std::max(2.0f, bx(hi) - bx(lo)), static_cast<float>(_h - 6)));
		}
		_g.setFont(juce::FontOptions(12.0f));
		_g.setColour(moves || selected ? g_text : g_dim);
		_g.drawText("$" + hex2(static_cast<uint32_t>(_row)), 6, 0, 30, _h, juce::Justification::centredLeft);
		if(const auto it = m_cellNames.find({static_cast<int>(lp.dsp), _row + (lp.y ? 64 : 0)}); it != m_cellNames.end())
			_g.drawText(it->second, static_cast<int>(x0) + 2, 0, static_cast<int>(bw), _h, juce::Justification::centredLeft, true);
		_g.drawText(juce::String(static_cast<float>(c.now) / g_fullScale, 4), _w - 64, 0, 58, _h, juce::Justification::centredRight);
	}

	void ScopeView::listBoxItemClicked(const int _row, const juce::MouseEvent&)
	{
		const auto& lp = m_probes[static_cast<size_t>(m_listProbe)];
		m_settings.show[static_cast<size_t>(S::Probe1 + m_listProbe)] = true;
		setProbe(m_listProbe, lp.dsp, lp.y, static_cast<uint32_t>(_row));
	}

	void ScopeView::paint(juce::Graphics& _g)
	{
		_g.fillAll(juce::Colour(0xff35263d));	// the panel's face colour
	}

	void ScopeView::resized()
	{
		auto r = getLocalBounds().reduced(6);
		auto cells = r.removeFromRight(330);
		r.removeFromRight(6);
		auto top = r.removeFromTop(26);
		const auto place = [&](juce::Component& _c, const int _w) { _c.setBounds(top.removeFromLeft(_w).reduced(1, 0)); top.removeFromLeft(4); };
		place(m_outShow[0], 64);
		place(m_outShow[1], 64);
		place(m_outPair, 110);
		place(m_trigger, 130);
		place(m_level, 76);
		place(m_time, 106);
		place(m_freeze, 64);
		// The probes, a row each; the gains and Align at the rows' right.
		std::array<juce::Component*, S::Probes> right{&m_outGain, &m_probeGain, &m_align, nullptr};
		for(size_t i = 0; i < m_rows.size(); ++i)
		{
			auto& row = m_rows[i];
			r.removeFromTop(3);
			top = r.removeFromTop(24);
			place(row.show, 44);
			place(row.module, 300);
			place(row.dsp, 76);
			place(row.area, 50);
			place(row.address, 64);
			if(right[i])
			{
				top.removeFromLeft(12);
				place(*right[i], 190);
			}
		}
		r.removeFromTop(4);
		m_plot.setBounds(r);
		auto head = cells.removeFromTop(26);
		m_listFor.setBounds(head.removeFromLeft(130));
		head.removeFromLeft(6);
		m_cellsTitle.setBounds(head);
		cells.removeFromTop(4);
		m_cellList.setBounds(cells);
	}

	ScopeWindow::ScopeWindow(g1::Microcontroller& _mc, std::function<void()> _onClose)
		: DocumentWindow("G1-Emu Scope", juce::Colours::black, DocumentWindow::closeButton | DocumentWindow::minimiseButton), m_onClose(std::move(_onClose))
	{
		setUsingNativeTitleBar(true);
		setContentOwned(new ScopeView(_mc), true);
		setResizable(true, false);
		setResizeLimits(900, 480, 4000, 3000);
		centreWithSize(getWidth(), getHeight());
		setVisible(true);
	}
}
