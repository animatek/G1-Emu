#include "Scope.h"

#include "engine.h"

#include <algorithm>
#include <cmath>

namespace g1gui
{
	namespace
	{
		using Frame = g1::Probe::Frame;
		constexpr double g_rate = 96000.0;			// one probe frame per sample
		constexpr float g_fullScale = 8388608.0f;	// a 24-bit word
		constexpr int g_frames = 1 << 15;			// read per picture: 0.34 s, enough for 4 periods at 12 Hz
		constexpr int g_cellsTicks = 3;				// the cells, every third picture (10 a second)
		constexpr int g_cellsWindow = 10;			// their extremes, over that many updates (1 s)

		const juce::Colour g_back(0xff101014), g_grid(0xff262630), g_axis(0xff3c3c4a), g_text(0xffe8e8f0), g_dim(0xff8a8a9a);
		const std::array<juce::Colour, ScopeSettings::Traces> g_colours{juce::Colour(0xffe8d04a), juce::Colour(0xff4ac8e8), juce::Colour(0xffe8609a)};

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

		juce::String traceName(const int _t, const ScopeSettings& _s, const juce::String& _probe)
		{
			if(_t == ScopeSettings::Probe)
				return _probe;
			return "Out " + juce::String(_s.outPair * 2 + _t + 1);
		}
	}

	ScopePicture makeScopePicture(const std::vector<Frame>& _out, const std::vector<Frame>& _probe, const ScopeSettings& _s)
	{
		ScopePicture p;
		const bool same = &_out == &_probe;
		const bool haveOut = !_out.empty(), haveProbe = !_probe.empty();
		if(!haveOut && !haveProbe)
			return p;

		// Line both up by block number, relative to the newest block of either.
		const uint32_t ref = haveOut ? _out.back().block : _probe.back().block;
		const auto rel = [ref](const uint32_t _b) { return static_cast<int32_t>(_b - ref); };
		const size_t a0 = contiguousFrom(_out), b0 = contiguousFrom(_probe);
		int32_t first = INT32_MIN, last = INT32_MAX;
		if(haveOut)
		{
			first = std::max(first, rel(_out[a0].block));
			last = std::min(last, rel(_out.back().block));
		}
		if(haveProbe && !same)
		{
			first = std::max(first, rel(_probe[b0].block));
			last = std::min(last, rel(_probe.back().block));
		}
		const int len = last - first + 1;
		if(len < 4)
			return p;

		std::array<std::vector<float>, ScopeSettings::Traces> series;
		std::array<bool, ScopeSettings::Traces> have{haveOut, haveOut, haveProbe};
		for(int t = 0; t < ScopeSettings::Traces; ++t)
		{
			if(!have[t])
				continue;
			const auto& src = t == ScopeSettings::Probe ? _probe : _out;
			const size_t base = (t == ScopeSettings::Probe ? b0 : a0) + static_cast<size_t>(first - rel(src[t == ScopeSettings::Probe ? b0 : a0].block));
			series[t].resize(static_cast<size_t>(len));
			const int ch = t == ScopeSettings::Probe ? 2 : t;
			// The outputs less the last DSP's offset, as the audio gets them (Engine::OutputDc).
			const int32_t dc = t == ScopeSettings::Probe ? 0 : g1app::Engine::OutputDc;
			for(int i = 0; i < len; ++i)
				series[t][static_cast<size_t>(i)] = static_cast<float>(src[base + static_cast<size_t>(i)].v[ch] - dc) / g_fullScale;
		}

		// Rising crossings of the trigger trace, with hysteresis, each at its fraction of a sample.
		std::vector<double> crossings;
		if(_s.trigger < ScopeSettings::Traces && have[_s.trigger])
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
		int start = len - 1 - w;
		for(auto it = crossings.rbegin(); it != crossings.rend(); ++it)
		{
			const int s = static_cast<int>(std::floor(*it));
			if(s + w + 1 < len)
			{
				start = s;
				p.offset = static_cast<float>(*it - s);
				p.triggered = true;
				break;
			}
		}
		p.samples = w;
		for(int t = 0; t < ScopeSettings::Traces; ++t)
		{
			if(!have[t])
				continue;
			p.valid[t] = true;
			p.v[t].assign(series[t].begin() + start, series[t].begin() + start + w + 1);
			for(const float v : p.v[t])
				p.peak[t] = std::max(p.peak[t], std::abs(v));
		}
		const float outPeak = std::max(_s.show[0] ? p.peak[0] : 0.0f, _s.show[1] ? p.peak[1] : 0.0f);
		p.gain[0] = _s.gain[0] > 0 ? _s.gain[0] : autoGain(outPeak);
		p.gain[1] = _s.gain[1] > 0 ? _s.gain[1] : autoGain(p.peak[2]);
		return p;
	}

	// ---- the plot

	void ScopePlot::show(ScopePicture _p, const ScopeSettings& _s, const juce::String& _probeName)
	{
		m_pic = std::move(_p);
		m_settings = _s;
		m_probeName = _probeName;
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
			for(int t = 0; t < ScopeSettings::Traces; ++t)
			{
				if(!p.valid[t] || !m_settings.show[t])
					continue;
				const auto& v = p.v[t];
				const float gain = p.gain[t == ScopeSettings::Probe ? 1 : 0];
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
		for(int t = 0; t < ScopeSettings::Traces; ++t)
		{
			if(!m_settings.show[t])
				continue;
			const float gain = p.gain[t == ScopeSettings::Probe ? 1 : 0];
			juce::String s = traceName(t, m_settings, m_probeName);
			if(p.valid[t] && p.peak[t] <= 0)
				s << "   silent";
			else if(p.valid[t])
				s << "   peak " << juce::String(dbfs(p.peak[t]), 1) << " dBFS (" << juce::String(p.peak[t], 5) << ")   x" << juce::String(static_cast<int>(gain))
				  << (m_settings.gain[t == ScopeSettings::Probe ? 1 : 0] > 0 ? "" : " auto");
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
		if(m_settings.trigger >= ScopeSettings::Traces)
			bottom << "    free running";
		else
			bottom << "    trigger " << traceName(m_settings.trigger, m_settings, m_probeName) << (m_settings.triggerAtMid ? " at mid" : " at 0")
				   << (p.triggered ? "" : " (none: free running)");
		_g.setColour(g_dim);
		_g.drawText(bottom, 8, getHeight() - 22, getWidth() - 16, 16, juce::Justification::centredLeft);
	}

	// ---- the view

	ScopeView::ScopeView(g1::Microcontroller& _mc) : m_mc(_mc), m_since(_mc.dspCount(), 0)
	{
		addAndMakeVisible(m_plot);
		const char* names[] = {"Out A", "Out B", "Probe"};
		for(int t = 0; t < ScopeSettings::Traces; ++t)
		{
			auto& b = m_showButtons[static_cast<size_t>(t)];
			b.setButtonText(names[t]);
			b.setColour(juce::ToggleButton::textColourId, g_colours[static_cast<size_t>(t)]);
			b.setColour(juce::ToggleButton::tickColourId, g_colours[static_cast<size_t>(t)]);
			b.setToggleState(m_settings.show[static_cast<size_t>(t)], juce::dontSendNotification);
			b.onClick = [this, t] { m_settings.show[static_cast<size_t>(t)] = m_showButtons[static_cast<size_t>(t)].getToggleState(); };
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
			box->setTooltip("Vertical gain: full height is a full-scale word divided by it. Auto takes the power of two that fits the peak");
		}

		m_freeze.setClickingTogglesState(true);
		m_freeze.setTooltip("Hold the picture");
		m_freeze.onClick = [this] { m_frozen = m_freeze.getToggleState(); };

		for(uint32_t d = 0; d < m_mc.dspCount(); ++d)
			m_dsp.addItem("DSP " + juce::String(d), static_cast<int>(1 + d));
		m_dsp.onChange = [this] { setProbe(static_cast<uint32_t>(m_dsp.getSelectedId() - 1), m_probeY, m_probeAddress); };
		m_dsp.setTooltip("The DSP the probe reads: the voices fill DSP 0 first");
		m_area.addItem("X", 1);
		m_area.addItem("Y", 2);
		m_area.onChange = [this] { setProbe(m_probeDsp, m_area.getSelectedId() == 2, m_probeAddress); };
		m_area.setTooltip("X: the cable cells (X:$00-$3F) and the audio modules' parameters; Y: their state");
		m_address.setTooltip("The address the probe reads, in hex. A module's output is the cable cell it writes: pick it in the list");
		m_address.setInputRestrictions(6, "0123456789abcdefABCDEF$x");
		const auto takeAddress = [this]
		{
			const auto t = m_address.getText().trim().removeCharacters("$xX");
			if(t.isNotEmpty())
				setProbe(m_probeDsp, m_probeY, static_cast<uint32_t>(t.getHexValue32()));
			else
				syncControls();
		};
		m_address.onReturnKey = takeAddress;
		m_address.onFocusLost = takeAddress;

		m_cellsTitle.setColour(juce::Label::textColourId, g_text);
		m_cellsTitle.setFont(juce::FontOptions(13.0f));
		m_cellList.setRowHeight(15);
		m_cellList.setColour(juce::ListBox::backgroundColourId, g_back);
		m_cellList.setTooltip("The probed DSP's first 64 words now, with how far each moved in the last second (bright: it moves). Click one to probe it");

		for(auto* c : std::initializer_list<juce::Component*>{&m_outPair, &m_trigger, &m_level, &m_time, &m_outGain, &m_probeGain, &m_freeze, &m_dsp, &m_area, &m_address, &m_cellsTitle, &m_cellList})
			addAndMakeVisible(*c);

		applyProbes();
		syncControls();
		setSize(1060, 480);
		startTimerHz(30);
	}

	ScopeView::~ScopeView()
	{
		stopTimer();
		for(uint32_t d = 0; d < m_mc.dspCount(); ++d)
			if(m_mc.getDsp(d).hasProbe())
				m_mc.getDsp(d).probe().off();
	}

	juce::String ScopeView::probeName() const
	{
		return "DSP " + juce::String(m_probeDsp) + (m_probeY ? " Y:$" : " X:$") + juce::String::toHexString(static_cast<int>(m_probeAddress)).paddedLeft('0', 2).toUpperCase();
	}

	void ScopeView::syncControls()
	{
		m_outPair.setSelectedId(m_settings.outPair + 1, juce::dontSendNotification);
		m_showButtons[0].setButtonText("Out " + juce::String(m_settings.outPair * 2 + 1));
		m_showButtons[1].setButtonText("Out " + juce::String(m_settings.outPair * 2 + 2));
		m_trigger.clear(juce::dontSendNotification);
		for(int t = 0; t < ScopeSettings::Traces; ++t)
			m_trigger.addItem("Trigger " + (t == ScopeSettings::Probe ? juce::String("Probe") : "Out " + juce::String(m_settings.outPair * 2 + t + 1)), t + 1);
		m_trigger.addItem("Free running", ScopeSettings::Traces + 1);
		m_trigger.setSelectedId(m_settings.trigger + 1, juce::dontSendNotification);
		m_level.setSelectedId(m_settings.triggerAtMid ? 1 : 2, juce::dontSendNotification);
		if(m_settings.periods > 0)
			m_time.setSelectedId(static_cast<int>(1 + (std::find(g_periodChoices.begin(), g_periodChoices.end(), m_settings.periods) - g_periodChoices.begin())), juce::dontSendNotification);
		else
			m_time.setSelectedId(static_cast<int>(100 + (std::find(g_msChoices.begin(), g_msChoices.end(), m_settings.msPerDiv) - g_msChoices.begin())), juce::dontSendNotification);
		const auto gainId = [](const float _g) { return _g <= 0 ? 1 : 2 + static_cast<int>(std::lround(std::log2(_g))); };
		m_outGain.setSelectedId(gainId(m_settings.gain[0]), juce::dontSendNotification);
		m_probeGain.setSelectedId(gainId(m_settings.gain[1]), juce::dontSendNotification);
		m_dsp.setSelectedId(static_cast<int>(m_probeDsp + 1), juce::dontSendNotification);
		m_area.setSelectedId(m_probeY ? 2 : 1, juce::dontSendNotification);
		m_address.setText("$" + juce::String::toHexString(static_cast<int>(m_probeAddress)).paddedLeft('0', 2).toUpperCase(), false);
		m_showButtons[ScopeSettings::Probe].setButtonText("Probe " + probeName());
		m_cellsTitle.setText("DSP " + juce::String(m_probeDsp) + (m_probeY ? "  Y:$00-$3F" : "  X:$00-$3F (cable cells)"), juce::dontSendNotification);
		m_cellList.repaint();
	}

	void ScopeView::setProbe(const uint32_t _dsp, const bool _y, const uint32_t _address)
	{
		const bool newArea = _dsp != m_probeDsp || _y != m_probeY;
		m_probeDsp = std::min(_dsp, m_mc.dspCount() - 1);
		m_probeY = _y;
		m_probeAddress = std::min<uint32_t>(_address, 0xffff);
		if(newArea)
			m_cells = {};
		applyProbes();
		syncControls();
	}

	// The output DSP's channels 0/1 read the outputs; channel 2 of the probed DSP reads the probe.
	void ScopeView::applyProbes()
	{
		const auto outDsp = m_mc.outputDsp().index();
		const g1::Probe::Source probe{m_probeY ? g1::Probe::Kind::Y : g1::Probe::Kind::X, m_probeAddress};
		for(uint32_t d = 0; d < m_mc.dspCount(); ++d)
		{
			auto& dsp = m_mc.getDsp(d);
			if(d != outDsp && d != m_probeDsp)
			{
				if(dsp.hasProbe())
					dsp.probe().off();
				continue;
			}
			auto& p = dsp.probe();
			m_since[d] = p.written();
			const auto out = [&](const uint32_t _n) { return d == outDsp ? g1::Probe::Source{g1::Probe::Kind::Output, _n} : g1::Probe::Source{}; };
			p.set(0, out(static_cast<uint32_t>(m_settings.outPair * 2)));
			p.set(1, out(static_cast<uint32_t>(m_settings.outPair * 2 + 1)));
			p.set(2, d == m_probeDsp ? probe : g1::Probe::Source{});
		}
	}

	void ScopeView::refresh()
	{
		if(++m_cellTicks % g_cellsTicks == 0)
			updateCells();
		if(m_frozen)
			return;
		// Not the frames read with the sources before the last change.
		const auto read = [this](g1::Dsp& _dsp, std::vector<Frame>& _into)
		{
			auto& probe = _dsp.probe();
			_into.resize(static_cast<size_t>(std::min<uint64_t>(g_frames, probe.written() - m_since[_dsp.index()])));
			_into.resize(probe.newest(_into.data(), _into.size()));
		};
		auto& outDsp = m_mc.outputDsp();
		read(outDsp, m_out);
		const bool same = outDsp.index() == m_probeDsp;
		if(!same)
			read(m_mc.getDsp(m_probeDsp), m_probe);
		m_picture = makeScopePicture(m_out, same ? m_out : m_probe, m_settings);
		m_plot.show(m_picture, m_settings, probeName());
	}

	void ScopeView::timerCallback() { refresh(); }

	// The probed DSP's words $00-$3F, read between samples from this thread: a view, nothing more.
	void ScopeView::updateCells()
	{
		auto& mem = m_mc.getDsp(m_probeDsp).dsp().memory();
		const auto area = m_probeY ? dsp56k::MemArea_Y : dsp56k::MemArea_X;
		const bool roll = (m_cellTicks / g_cellsTicks) % g_cellsWindow == 0;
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
		const bool selected = static_cast<uint32_t>(_row) == m_probeAddress;
		if(selected)
			_g.fillAll(g_colours[ScopeSettings::Probe].withAlpha(0.3f));
		const int32_t lo = std::min(c.lo, c.prevLo), hi = std::max(c.hi, c.prevHi);
		const bool moves = c.changes + c.prevChanges > 0;
		// The range it moved over, on +-0.5 (a stock oscillator peaks at 0.25).
		const float x0 = 70.0f, bw = static_cast<float>(_w) - x0 - 76.0f;
		const auto bx = [&](const int32_t _v) { return x0 + bw * (0.5f + std::clamp(static_cast<float>(_v) / g_fullScale, -0.5f, 0.5f)); };
		_g.setColour(g_grid);
		_g.drawVerticalLine(juce::roundToInt(x0 + bw * 0.5f), 2.0f, static_cast<float>(_h - 2));
		if(c.seen)
		{
			_g.setColour((moves ? g_colours[ScopeSettings::Probe] : g_dim).withAlpha(moves ? 0.9f : 0.5f));
			_g.fillRect(juce::Rectangle<float>(bx(lo), 4.0f, std::max(2.0f, bx(hi) - bx(lo)), static_cast<float>(_h - 8)));
		}
		_g.setFont(juce::FontOptions(12.0f));
		_g.setColour(moves || selected ? g_text : g_dim);
		_g.drawText("$" + juce::String::toHexString(_row).paddedLeft('0', 2).toUpperCase(), 6, 0, 30, _h, juce::Justification::centredLeft);
		_g.drawText(juce::String::toHexString(c.now & 0xffffff).paddedLeft('0', 6), 30, 0, 44, _h, juce::Justification::centredLeft);
		_g.drawText(juce::String(static_cast<float>(c.now) / g_fullScale, 4), _w - 72, 0, 66, _h, juce::Justification::centredRight);
	}

	void ScopeView::listBoxItemClicked(const int _row, const juce::MouseEvent&)
	{
		setProbe(m_probeDsp, m_probeY, static_cast<uint32_t>(_row));
	}

	void ScopeView::paint(juce::Graphics& _g)
	{
		_g.fillAll(juce::Colour(0xff35263d));	// the panel's face colour
	}

	void ScopeView::resized()
	{
		auto r = getLocalBounds().reduced(6);
		auto cells = r.removeFromRight(250);
		r.removeFromRight(6);
		auto top = r.removeFromTop(26);
		const auto place = [&](juce::Component& _c, const int _w) { _c.setBounds(top.removeFromLeft(_w).reduced(1, 0)); top.removeFromLeft(4); };
		place(m_showButtons[0], 64);
		place(m_showButtons[1], 64);
		place(m_outPair, 110);
		place(m_trigger, 130);
		place(m_level, 80);
		place(m_time, 110);
		place(m_outGain, 120);
		place(m_freeze, 64);
		r.removeFromTop(4);
		top = r.removeFromTop(26);
		place(m_showButtons[2], 170);
		place(m_dsp, 80);
		place(m_area, 50);
		place(m_address, 70);
		place(m_probeGain, 130);
		r.removeFromTop(4);
		m_plot.setBounds(r);
		m_cellsTitle.setBounds(cells.removeFromTop(26));
		cells.removeFromTop(4);
		m_cellList.setBounds(cells);
	}

	ScopeWindow::ScopeWindow(g1::Microcontroller& _mc, std::function<void()> _onClose)
		: DocumentWindow("G1-Emu Scope", juce::Colours::black, DocumentWindow::closeButton | DocumentWindow::minimiseButton), m_onClose(std::move(_onClose))
	{
		setUsingNativeTitleBar(true);
		setContentOwned(new ScopeView(_mc), true);
		setResizable(true, false);
		setResizeLimits(800, 360, 4000, 3000);
		centreWithSize(getWidth(), getHeight());
		setVisible(true);
	}
}
