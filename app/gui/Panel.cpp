#include "Panel.h"

#include "LcdFont.h"
#include "midirouting.h"
#include "g1Lib/g1format.h"
#include "G1Skin.h"
#include "hostlog.h"
#include "g1Lib/g1osversion.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace g1gui
{
	namespace
	{
		constexpr const auto& g_knobAdc = g1::KnobMap::KnobAdc;

		// A knob's value as the editor reads it; _hz: a pitch with a Hz reading in Hz, not as a note.
		std::string knobValue(const g1::KnobInfo& _k, const bool _hz)
		{
			return _hz && g1::hasHzReading(_k.type, _k.param) ? g1::formatHz(_k.value) : g1::formatValue(_k.type, _k.param, _k.value);
		}

		// Buttons (matrix row.bit), identified by pressing them one by one with g1patchtest.
		constexpr MatrixBit g_btnA{0, 2}, g_btnB{0, 3}, g_btnC{0, 4}, g_btnD{0, 5};
		constexpr MatrixBit g_btnStore{0, 6}, g_btnSystem{0, 7}, g_btnEdit{1, 2}, g_btnPatchLoad{1, 3};
		constexpr MatrixBit g_btnUp{1, 4}, g_btnLeft{1, 5}, g_btnDown{1, 6}, g_btnRight{1, 7};
		constexpr MatrixBit g_btnPanelSplit{2, 2}, g_btnFind{2, 3}, g_btnAssign{2, 6}, g_btnShift{2, 7};
		// Oct Shift -/+ belong to the keyboard model: the rack's OS steps the active slot's shift
		// with them but neither lights their five LEDs nor transposes anything (NOTES.md, "The
		// panel"). The window lights the LEDs from the shift, and the hosts move the notes
		// (MidiRouting).
		constexpr MatrixBit g_btnOctDown{2, 4}, g_btnOctUp{2, 5};
		constexpr std::array<float, 5> g_octLedX = {96.0f, 144.0f, 192.0f, 240.0f, 288.0f};	// -2 to +2
		constexpr float g_octLedY = 748.5f;
		constexpr float g_octaveShiftX = 75.0f, g_octaveShiftY = 766.0f;	// its label and strip (skin/octave_shift.png), over the background

		// LEDs (active low). Knob LEDs: knob k (0-17) in row k%3, bit 1+k/3.
		constexpr std::array<MatrixBit, 4> g_slotLeds = {MatrixBit{0, 7}, MatrixBit{1, 7}, MatrixBit{2, 7}, MatrixBit{3, 7}};
		constexpr std::array<MatrixBit, 4> g_modeLeds = {MatrixBit{3, 3}, MatrixBit{3, 4}, MatrixBit{3, 5}, MatrixBit{3, 6}};
		constexpr MatrixBit g_panelSplitLed{3, 2};

		const juce::Colour g_face(Panel::FaceColour), g_textLight(0xffe8e8f0);
		constexpr int g_extrasHeight = 60;	// what the extras drawer adds below the panel
		// A panel function's gesture: each button down or up this long before the next, for the
		// OS's scan of the panel (some 185 a second) to see it.
		constexpr int g_gestureStepMs = 80;
		constexpr float g_sectionsTop = 94.0f;	// the background's purple sections begin this far down

		// A rectangle in the background's pixels, in the panel's.
		juce::Rectangle<float> skf(const float _x, const float _y, const float _w, const float _h)
		{
			return juce::Rectangle<float>(_x, _y, _w, _h).transformedBy(juce::AffineTransform::scale(Panel::SkinScale));
		}
		juce::Rectangle<int> sk(const float _x, const float _y, const float _w, const float _h)
		{
			return skf(_x, _y, _w, _h).toNearestInt();
		}

		// A component holding a sprite gets whole pixels; the sprite keeps its exact place inside
		// them (a knob a pixel off its ring shows against the ticks).
		void place(juce::Component& _c, const juce::Rectangle<float> _exact)
		{
			const auto bounds = _exact.getSmallestIntegerContainer();
			_c.setBounds(bounds);
			auto& p = _c.getProperties();
			p.set("spriteX", _exact.getX() - static_cast<float>(bounds.getX()));
			p.set("spriteY", _exact.getY() - static_cast<float>(bounds.getY()));
			p.set("spriteW", _exact.getWidth());
			p.set("spriteH", _exact.getHeight());
		}

		juce::Rectangle<float> spriteArea(const juce::Component& _c)
		{
			const auto& p = _c.getProperties();
			if(!p.contains("spriteW"))
				return _c.getLocalBounds().toFloat();
			return {static_cast<float>(p["spriteX"]), static_cast<float>(p["spriteY"]), static_cast<float>(p["spriteW"]), static_cast<float>(p["spriteH"])};
		}

		// Smaller in halves first, so that no step skips pixels, as mipmaps would.
		juce::Image scaledTo(juce::Image _img, const int _w, const int _h)
		{
			while(_img.getWidth() >= _w * 2 && _img.getHeight() >= _h * 2)
				_img = _img.rescaled(_img.getWidth() / 2, _img.getHeight() / 2, juce::Graphics::highResamplingQuality);
			return _img.getWidth() == _w && _img.getHeight() == _h ? _img : _img.rescaled(_w, _h, juce::Graphics::highResamplingQuality);
		}
	}

	// One PNG: a single image, or frames of the same size in rows (a knob's 128 positions, a
	// button up and down). Each frame is scaled once to the screen's pixels where it is drawn and
	// kept, so a knob turning only picks frames. Only the last few sizes are kept: resizing the
	// window passes through hundreds.
	class Sprite
	{
	public:
		Sprite(const void* _png, const int _size, const int _frameW, const int _frameH, const int _count)
			: Sprite(juce::ImageCache::getFromMemory(_png, _size), _frameW, _frameH, _count) {}

		Sprite(juce::Image _sheet, const int _frameW, const int _frameH, const int _count)
			: m_sheet(std::move(_sheet)), m_w(_frameW), m_h(_frameH), m_count(_count)
			, m_cols(std::max(1, m_sheet.getWidth() / _frameW))
		{
			jassert(m_sheet.isValid() && (m_count + m_cols - 1) / m_cols * m_h <= m_sheet.getHeight());
		}

		int count() const { return m_count; }
		juce::Point<int> frameSize() const { return {m_w, m_h}; }

		// With _tint, the frame's shape filled with that colour instead (it lights a held button).
		void draw(juce::Graphics& _g, const int _frame, const juce::Rectangle<float> _dest, const juce::Colour _tint = {}) const
		{
			const float scale = _g.getInternalContext().getPhysicalPixelScaleFactor();
			const int w = std::max(1, juce::roundToInt(_dest.getWidth() * scale)), h = std::max(1, juce::roundToInt(_dest.getHeight() * scale));
			const auto& img = frame(std::clamp(_frame, 0, m_count - 1), w, h);
			if(!_tint.isTransparent())
				_g.setColour(_tint);
			_g.drawImage(img, _dest, juce::RectanglePlacement::stretchToFit, !_tint.isTransparent());
		}

	private:
		static constexpr size_t MaxSizes = 3;	// a panel on two screens of different scales, and one more

		struct Sized
		{
			std::vector<juce::Image> frames;
			uint64_t used = 0;
		};

		const juce::Image& frame(const int _frame, const int _w, const int _h) const
		{
			auto it = m_cache.find({_w, _h});
			if(it == m_cache.end())
			{
				if(m_cache.size() >= MaxSizes)
					m_cache.erase(std::min_element(m_cache.begin(), m_cache.end(), [](const auto& _a, const auto& _b) { return _a.second.used < _b.second.used; }));
				it = m_cache.emplace(std::make_pair(_w, _h), Sized{std::vector<juce::Image>(static_cast<size_t>(m_count)), 0}).first;
			}
			it->second.used = ++m_clock;
			auto& img = it->second.frames[static_cast<size_t>(_frame)];
			if(img.isNull())
				img = scaledTo(m_sheet.getClippedImage({_frame % m_cols * m_w, _frame / m_cols * m_h, m_w, m_h}), _w, _h);
			return img;
		}

		juce::Image m_sheet;
		int m_w, m_h, m_count, m_cols;
		mutable std::map<std::pair<int, int>, Sized> m_cache;
		mutable uint64_t m_clock = 0;
	};

	namespace
	{
		// The dial's ridges are all alike, so a picture of it does not show it turning: it is
		// turned here, through one ridge in DialSteps frames, after which it looks as it started.
		// So little turning leaves the light on it where it was. The picture (skin/dial.png, the
		// first frame) is DialFrame pixels square with the knob's centre in its middle; DialRidges
		// must be its count, and the ridges evenly spaced, or the loop jumps where they are not.
		// The thumb indent shows the whole turn (DialView::paint): Mike Fiction's painted one, cut
		// out of the knob (skin/dial_indent.png, its centre at IndentX/Y in it) and slid round the
		// face without turning, so the light on it stays where it is.
		constexpr int DialSteps = 12, DialFrame = 236, DialRidges = 64;
		constexpr float IndentRadius = 58.5f;					// from the knob's centre, straight up as painted
		constexpr float IndentSize = 48, IndentX = 24, IndentY = 23.5f;

		juce::Image makeDialLoop()
		{
			const auto knob = juce::ImageCache::getFromMemory(G1Skin::dial_png, G1Skin::dial_pngSize).getClippedImage({0, 0, DialFrame, DialFrame});
			juce::Image sheet(juce::Image::ARGB, DialFrame, DialFrame * DialSteps, true);
			juce::Graphics g(sheet);
			g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
			constexpr float centre = DialFrame / 2.0f;
			for(int i = 0; i < DialSteps; ++i)
			{
				const float angle = juce::MathConstants<float>::twoPi / static_cast<float>(DialRidges) * static_cast<float>(i) / static_cast<float>(DialSteps);
				g.drawImageTransformed(knob, juce::AffineTransform::rotation(angle, centre, centre).translated(0.0f, static_cast<float>(DialFrame * i)));
			}
			return sheet;
		}
	}

	struct Skin
	{
		Sprite background{G1Skin::background_png, G1Skin::background_pngSize, 3000, 1238, 1};
		Sprite knob{G1Skin::knob_png, G1Skin::knob_pngSize, 113, 113, 128};			// 0: fully left
		Sprite dial{makeDialLoop(), DialFrame, DialFrame, DialSteps};					// one ridge's turn, a loop
		Sprite dialIndent{G1Skin::dial_indent_png, G1Skin::dial_indent_pngSize, 48, 48, 1};
		Sprite dialShadow{G1Skin::dial_shadow_png, G1Skin::dial_shadow_pngSize, 289, 289, 1};
		Sprite buttonWide{G1Skin::button_wide_png, G1Skin::button_wide_pngSize, 180, 90, 2};	// up, down
		Sprite buttonWideHeld{G1Skin::button_wide_held_png, G1Skin::button_wide_held_pngSize, 180, 90, 1};	// latched or held by a key
		Sprite buttonGrey{G1Skin::button_grey_png, G1Skin::button_grey_pngSize, 180, 90, 2};	// the page buttons: up, down
		Sprite buttonTall{G1Skin::button_tall_png, G1Skin::button_tall_pngSize, 90, 180, 2};
		Sprite buttonTilted{G1Skin::button_tilted_png, G1Skin::button_tilted_pngSize, 148, 148, 2};	// centred on the button
		Sprite buttonTiltedHeld{G1Skin::button_tilted_held_png, G1Skin::button_tilted_held_pngSize, 148, 148, 1};
		Sprite knobShadow{G1Skin::knob_shadow_png, G1Skin::knob_shadow_pngSize, 100, 101, 1};		// its disk's centre at 33, 33
		Sprite led{G1Skin::led_png, G1Skin::led_pngSize, 70, 70, 2};					// off, on
		Sprite smallLcd{G1Skin::small_lcd_png, G1Skin::small_lcd_pngSize, 170, 57, 1};				// a knob's parameter display
		Sprite smallLcdDark{G1Skin::small_lcd_dark_png, G1Skin::small_lcd_dark_pngSize, 170, 57, 1};	// the same, nothing assigned
		Sprite octaveShift{G1Skin::octave_shift_png, G1Skin::octave_shift_pngSize, 235, 99, 1};		// OCT SHIFT and its keys' red strip, over the background
		Sprite octaveShiftOff{greyedOut(juce::ImageCache::getFromMemory(G1Skin::octave_shift_png, G1Skin::octave_shift_pngSize)), 235, 99, 1};	// the same with Octave Shift Off

	private:
		// Grey rather than see-through: the red strip at half opacity read as a pink smear over
		// the face, which looked broken (#92), not off.
		static juce::Image greyedOut(const juce::Image& _src)
		{
			auto img = _src.createCopy();
			img.desaturate();
			img.multiplyAllAlphas(0.55f);
			return img;
		}
	};

	namespace
	{
		// The panel holds the skin while it is open, so this only finds it.
		const Skin& skin() { return *juce::SharedResourcePointer<Skin>(); }

		// A point of a button, in its sprite's own pixels (where its shape is measured).
		juce::Point<float> inSprite(const juce::Component& _c, const Sprite& _sprite, const int _x, const int _y)
		{
			const auto size = _sprite.frameSize();
			const auto area = spriteArea(_c);
			return {(static_cast<float>(_x) - area.getX()) * static_cast<float>(size.x) / area.getWidth(),
				(static_cast<float>(_y) - area.getY()) * static_cast<float>(size.y) / area.getHeight()};
		}

		const juce::Rectangle<float> g_wideButton(36, 23, 114, 61);	// a wide button in its sprite, without its shadow

		const Sprite& buttonSprite(const PanelButton::Shape _shape)
		{
			switch(_shape)
			{
			case PanelButton::Shape::Tall:		return skin().buttonTall;
			case PanelButton::Shape::Tilted:	return skin().buttonTilted;
			default:							return skin().buttonWide;
			}
		}

		// Where each sprite goes, in the background's pixels (measured against the reference image).
		// The knobs are at 1:1, their pivot (56, 56 in the frame) on the centre of the background's
		// red ring, measured ring by ring: the rows are not quite straight.
		struct Centre { float x, y; };
		constexpr Centre g_masterKnob{192.5f, 276.5f};
		constexpr Centre g_knobs[18] = {
			{448.5f, 276.5f}, {448.5f, 516.5f}, {448.5f, 751.5f},		// 1-3
			{672.5f, 276.5f}, {672.5f, 516.5f}, {672.5f, 750.5f},		// 4-6
			{897.5f, 276.5f}, {897.5f, 516.5f}, {897.5f, 751.5f},		// 7-9
			{1121.5f, 276.5f}, {1121.5f, 516.5f}, {1121.5f, 750.5f},	// 10-12
			{1352.5f, 276.5f}, {1352.5f, 517.5f}, {1352.5f, 750.5f},	// 13-15
			{1582.5f, 277.5f}, {1582.5f, 517.5f}, {1582.5f, 751.5f}};	// 16-18
		constexpr float g_knobLedX[] = {517.5f, 741.5f, 966.5f, 1190.5f, 1421.5f, 1651.5f}, g_knobLedY[] = {194.5f, 435.5f, 667.5f};
		// The parameter displays, 170 x 57: centred on their knob, over its LED (which they replace
		// while shown), their bottom edge clear of the knob's number and ring.
		constexpr float g_knobLcdW = 170, g_knobLcdH = 57, g_knobLcdBottom[] = {208, 450, 681};
		// Their glass inside the artwork's frame, 2 lines of 11 characters, and its dots' size.
		constexpr int g_knobLcdCols = 11, g_knobLcdRows = 2;
		constexpr float g_knobLcdGlassW = g_knobLcdW * 0.92f, g_knobLcdGlassH = g_knobLcdH * 0.74f;
		constexpr float g_knobLcdDot = std::min(g_knobLcdGlassW / g_knobLcdCols / 6.0f, g_knobLcdGlassH / g_knobLcdRows / 9.0f);
		// The tooltips' display below the knobs: its glass, and one line of characters a little
		// larger than theirs.
		constexpr float g_tipX = 1225, g_tipY = 895, g_tipW = 482, g_tipH = 38;
		constexpr float g_tipDot = 2.9f;
		constexpr int g_tipCols = 26;
		// The page buttons (by their tops left, as wideAt), under the tooltips' display and centred on
		// it, half into its purple frame (which ends at 976), as on the Nord Lead 2x skin. Their labels
		// are the background's, centred under them; each LED at its label's left, level with its middle.
		// Presets and Settings: two more keys in the slots' row, right of D, at the same spacing.
		constexpr float g_pageX[2] = {2277.5f, 2397.5f};
		// The Synth Settings over the knobs' four sections, where Mike Fiction's frame fits them.
		juce::Rectangle<int> settingsFrame() { return sk(344, 130, 1343, 707); }
		constexpr float g_assignX = 2388, g_assignY = 453.5f;	// the tilted button's centre: as far from "Assign" as from "Morph"
		constexpr float g_modeX[] = {1798.5f, 1918.5f, 2037.5f, 2157.5f};	// the LEDs' centres; the buttons below
		constexpr float g_dialX = 2619, g_dialY = 580, g_dialSize = 233.8f;	// the knob (234 of 236) as large as before
	}

	const char* disclaimerText()
	{
		return
			"G1-Emu is an independent, open-source emulator of the Nord Modular G1.\n\n"
			"- It is not affiliated with, endorsed by or connected to Clavia DMI in any way. "
			"\"Nord\" and \"Nord Modular\" are trademarks of Clavia DMI.\n\n"
			"- No ROMs or firmware are included, and none will ever be provided. Please do not ask "
			"for them: you will not find them here.\n\n"
			"- There is no support. This is a pre-alpha community project, made in spare time. Bug "
			"reports and contributions are welcome on GitHub; requests for help, ROMs or builds are not.";
	}

	// ________________________________________________________________________
	// Display: 2 x 16 characters of 5x8 dots, like the HD44780.

	void LcdView::paint(juce::Graphics& _g)
	{
		// The glass painted over the background's, whose blurred dots would not match these.
		const auto area = getLocalBounds().toFloat();
		const bool on = m_lcd.displayOn();
		_g.setColour(on ? juce::Colour(0xff6aa52d) : juce::Colour(0xff4b7620));	// the background's glass
		_g.fillRect(area);
		_g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(0.35f), 0, 0, juce::Colours::transparentBlack, 0, 5.0f, false));
		_g.fillRect(area);
		if(!on)
			return;
		const auto glass = area.reduced(6.0f, 5.0f);

		constexpr int cols = 16, rows = 2;
		const float cellW = glass.getWidth() / cols, cellH = glass.getHeight() / rows;
		const float dot = std::min(cellW / 6.0f, cellH / 9.0f);
		const auto cg = m_lcd.cgram();
		const auto& font = lcdFont();
		const auto ink = juce::Colour(0xff141d06), ghost = juce::Colour(0xff619b29);

		for(int r = 0; r < rows; ++r)
		{
			const auto text = m_lcd.line(static_cast<uint32_t>(r), cols);
			for(int c = 0; c < cols; ++c)
			{
				const auto ch = c < static_cast<int>(text.size()) ? static_cast<uint8_t>(text[static_cast<size_t>(c)]) : uint8_t(' ');
				const float x0 = glass.getX() + c * cellW + (cellW - dot * 5.0f) * 0.5f;
				const float y0 = glass.getY() + r * cellH + (cellH - dot * 8.0f) * 0.5f;
				for(int y = 0; y < 8; ++y)
					for(int x = 0; x < 5; ++x)
					{
						bool px = false;
						if(ch < 16)
							px = (cg[static_cast<size_t>(ch & 7) * 8 + static_cast<size_t>(y)] & (0x10 >> x)) != 0;
						else if(ch >= 0x20 && ch < 0x80 && y < 7)
							px = (font[static_cast<size_t>(ch - 0x20)][static_cast<size_t>(x)] >> y) & 1;
						_g.setColour(px ? ink : ghost);
						_g.fillRect(x0 + x * dot, y0 + y * dot, dot * 0.86f, dot * 0.86f);
					}
			}
		}
	}

	// As a wide panel button (PanelButton), in grey: down while pressed, a touch lighter under the mouse.
	void PageButton::paintButton(juce::Graphics& _g, const bool _over, const bool _down)
	{
		const auto& sprite = skin().buttonGrey;
		const auto r = spriteArea(*this);
		sprite.draw(_g, _down ? 1 : 0, r);
		if(_over)
			sprite.draw(_g, _down ? 1 : 0, r, juce::Colours::white.withAlpha(0.07f));
	}

	bool PageButton::hitTest(const int _x, const int _y)
	{
		return !spriteArea(*this).isEmpty() && g_wideButton.contains(inSprite(*this, skin().buttonGrey, _x, _y));
	}

	void LedView::paint(juce::Graphics& _g)
	{
		_g.setOpacity(isEnabled() ? 1.0f : 0.5f);	// greyed out as a disabled button is
		skin().led.draw(_g, m_on ? 1 : 0, spriteArea(*this));
	}

	PanelButton::PanelButton(const juce::String& _name, g1::Microcontroller& _mc, const MatrixBit _bit, const Shape _shape)
		: juce::Button(_name), m_mc(_mc), m_bit(_bit), m_shape(_shape)
	{
		setLcdTip(*this, _name);
		if(!_bit.known())
		{
			setEnabled(false);
			setTooltip("Not yet identified in the panel matrix");
			return;
		}
		setTooltip("Right click: hold it down");
		setWantsKeyboardFocus(false);	// the keys are the panel's: see Panel::keyPressed
		onStateChange = [this] { update(); };
	}

	namespace
	{
		// When the held buttons' pulse started: one for all of them, so they glow together, and
		// restarted (lit) whenever another one is held.
		juce::uint32 g_pulseStart = 0;
	}

	void PanelButton::update()
	{
		if(held() && !m_wasHeld)
			g_pulseStart = juce::Time::getMillisecondCounter();
		m_wasHeld = held();
		const bool down = isDown() || held();
		if(down != m_down)
		{
			m_down = down;
			m_repeatUp = false;
			if(down)
				m_taken = takesPress && takesPress();
			if(!m_taken)
				setBit(down);
			m_pressedAt = juce::Time::getMillisecondCounter();
			if(const auto& callback = down ? onPress : onRelease)
				callback();
		}
		// The timer repeats a navigator key held with the mouse, and pulses a button held without it.
		if(!timerNeeded())
			stopTimer();
		else if(!isTimerRunning())
			startTimer(15);
		repaint();
	}

	void PanelButton::setBit(const bool _down)
	{
		m_mc.setButton(static_cast<uint32_t>(m_bit.row), static_cast<uint32_t>(m_bit.bit), _down);
	}

	namespace
	{
		// The repeat: after half a second held, let go for 40 ms and press for 80, about 8 presses
		// a second. Half a second, as a computer keyboard waits: a third caught slow clicks, which
		// moved two steps. The let-go must last long enough for the OS's scan of the panel to see
		// it: if presses get lost, lengthen g_repeatUpMs.
		constexpr juce::uint32 g_repeatDelayMs = 500, g_repeatUpMs = 40, g_repeatPeriodMs = 120;
		// A held button's glow: from dark to lit and back, once in this long.
		constexpr double g_pulsePeriodMs = 1200.0;
		// How long the G1 sees Shift let go after Shift + Random, for the OS to take the knobs.
		constexpr juce::uint32 g_shiftAfterRandomMs = 300;
		// And how long it sees Shift let go before the knobs move: the OS takes Shift's release at
		// its next scan of the buttons, and a knob it reads before that is lost (taken as Shift +
		// knob, which does nothing, and not read as a change again).
		constexpr juce::uint32 g_knobsAfterShiftMs = 60;
		// How long after Store the Presets page reads its bank again, for a store to be in it.
		constexpr int g_storeRereadMs = 1500;
		// The knob menu's MIDI controllers: the CCs a patch may use (the manual, "MIDI controllers"), in
		// groups, and how long the menu waits for what the patch has.
		constexpr int g_lastControl = 119, g_controlsPerGroup = 40, g_controlColumns = 3, g_bankChangeCc = 32, g_sustainCc = 64;
		constexpr juce::uint32 g_controlsWaitMs = 600;
		constexpr int g_takenItemId = 0x7fff0001;	// a taken CC's item: never chosen (it does not trigger)
		// MIDI Learn: its knob's display or LED pulses this many times a second, the display gently,
		// down to g_pulseLow of its light.
		constexpr double g_learnDisplayHz = 0.6, g_learnLedHz = 1.5;
		constexpr float g_pulseLow = 0.6f;
		// A knob the window has just turned (by hand, Random) shows its own position this long
		// before it follows the patch again: until the OS has read it, the patch's value is the old.
		constexpr juce::uint32 g_knobSettleMs = 500;
		// A knob the G1 moves (another patch or slot, the host, Random) turns into place like an
		// automated desk, as Mike Fiction's Waldorf Wave does it: this share of the remaining
		// distance each 60th of a second, whatever the frame rate (95 % of the way in 0.14 s).
		constexpr double g_knobTurnShare = 0.3;
		// But a knob moved a little at a time (a MIDI controller on what it moves, the host's
		// automation, an editor) is read at each frame while it moves and eases faster, this share
		// each 60th of a second: at the slow rate it lags behind a target that keeps moving, and the
		// panel's 30 looks a second alone make it step. A target moved by no more than
		// g_knobFollowSteps since the last look counts; it is read so until still for g_knobFollowHoldMs.
		constexpr double g_knobFollowShare = 0.5;
		constexpr double g_knobFollowSteps = 32.0;
		constexpr juce::uint32 g_knobFollowHoldMs = 300;
	}

	void PanelButton::setAutoRepeat(const bool _on)
	{
		m_autoRepeat = _on;
		setLatchable(!_on);
		if(isEnabled() && _on)
			setTooltip("Hold: repeats");
	}

	void PanelButton::setLatchable(const bool _on)
	{
		m_latchable = _on;
		if(isEnabled() && !m_autoRepeat)
			setTooltip(_on ? "Right click: hold it down" : "");
	}

	void PanelButton::pressAgain(const juce::uint32 _upMs)
	{
		if(!m_down)
			return;
		setBit(false);
		juce::Timer::callAfterDelay(static_cast<int>(_upMs), [b = juce::Component::SafePointer<PanelButton>(this), id = ++m_pressAgainId]
		{
			if(b != nullptr && b->m_down && b->m_pressAgainId == id)
				b->setBit(true);
		});
	}

	void PanelButton::timerCallback()
	{
		if(held())
			repaint();	// the pulse
		if(repeating())
			repeat();
		if(!timerNeeded())
			stopTimer();
	}

	void PanelButton::repeat()
	{
		const auto since = juce::Time::getMillisecondCounter() - m_pressedAt;
		if(since < g_repeatDelayMs)
			return;
		const bool up = (since - g_repeatDelayMs) % g_repeatPeriodMs < g_repeatUpMs;
		if(up != m_repeatUp)
		{
			m_repeatUp = up;
			setBit(!up);
		}
	}

	// A right click (Ctrl+click on a Mac) latches the button instead of pressing it, so several
	// can be down at once: hold A, click B, and the G1 sees both. Not a key held for nothing (the
	// navigator's, which repeat, and Panel Split): latched it would only stick. A left click on a
	// latched button lets it go, and is not a press of its own.
	void PanelButton::mouseDown(const juce::MouseEvent& _e)
	{
		m_unlatching = false;
		if(_e.mods.isPopupMenu())
		{
			if(isEnabled() && m_latchable)
			{
				m_latched = !m_latched;
				update();
			}
			return;
		}
		if(!m_latched)
			return juce::Button::mouseDown(_e);
		m_unlatching = true;
		unlatch();
	}

	void PanelButton::mouseDrag(const juce::MouseEvent& _e)
	{
		if(!_e.mods.isPopupMenu() && !m_unlatching)
			juce::Button::mouseDrag(_e);
	}

	void PanelButton::mouseUp(const juce::MouseEvent& _e)
	{
		if(!_e.mods.isPopupMenu() && !std::exchange(m_unlatching, false))
			juce::Button::mouseUp(_e);
	}

	void PanelButton::paintButton(juce::Graphics& _g, const bool _over, const bool _down)
	{
		const auto& sprite = buttonSprite(m_shape);
		const auto r = spriteArea(*this);
		const int frame = _down || held() ? 1 : 0;
		// Held without the mouse (latched, or by a key): its own picture where the skin has one,
		// the body alone with no shadow, fading in and out over the down one, so it shows that the
		// G1 sees it down.
		const float opacity = isEnabled() ? 1.0f : 0.5f;
		_g.setOpacity(opacity);
		sprite.draw(_g, frame, r);
		const Sprite* heldPicture = m_shape == Shape::Wide ? &skin().buttonWideHeld : m_shape == Shape::Tilted ? &skin().buttonTiltedHeld : nullptr;
		if(held() && heldPicture)
		{
			const double t = static_cast<double>(juce::Time::getMillisecondCounter() - g_pulseStart) / g_pulsePeriodMs;
			const float glow = 0.5f + 0.5f * static_cast<float>(std::cos(t * juce::MathConstants<double>::twoPi));	// lit when it starts
			_g.setOpacity(opacity * glow);
			heldPicture->draw(_g, 0, r);
			_g.setOpacity(opacity);
		}
		if(_over && isEnabled() && !held())	// held, its glow is what it shows
			sprite.draw(_g, frame, r, juce::Colours::white.withAlpha(0.07f));
	}

	// The button itself, not its shadow nor the transparent rest of the frame: the frames of
	// neighbouring buttons overlap.
	bool PanelButton::hitTest(const int _x, const int _y)
	{
		if(spriteArea(*this).isEmpty())
			return false;
		const auto p = inSprite(*this, buttonSprite(m_shape), _x, _y);
		switch(m_shape)
		{
		case Shape::Wide:	return g_wideButton.contains(p);
		case Shape::Tall:	return juce::Rectangle<float>(21, 36, 60, 117).contains(p);
		case Shape::Tilted:	return p.getDistanceFrom({74, 74}) < 56.0f;
		}
		return false;
	}

	namespace
	{
		// The icons, drawn on a 24 x 24 grid and scaled into the button.

		// Eight teeth and a ring, all overlapping: non-zero winding fills them as one. The hole is
		// painted over it by the button, in its own colour.
		juce::Path gearIcon()
		{
			juce::Path p;
			for(int i = 0; i < 8; ++i)
			{
				juce::Path tooth;
				tooth.addRoundedRectangle(10.5f, 1.5f, 3.0f, 5.0f, 0.8f);
				tooth.applyTransform(juce::AffineTransform::rotation(juce::MathConstants<float>::twoPi * static_cast<float>(i) / 8.0f, 12.0f, 12.0f));
				p.addPath(tooth);
			}
			p.addEllipse(4.5f, 4.5f, 15.0f, 15.0f);
			return p;
		}

		juce::Path warningIcon()
		{
			juce::Path p;
			p.startNewSubPath(12.0f, 2.0f);
			p.lineTo(23.0f, 21.5f);
			p.lineTo(1.0f, 21.5f);
			p.closeSubPath();
			p = p.createPathWithRoundedCorners(2.0f);
			p.setUsingNonZeroWinding(false);	// the exclamation mark is cut out of the triangle
			p.addRoundedRectangle(10.6f, 8.0f, 2.8f, 7.5f, 1.2f);
			p.addEllipse(10.5f, 16.8f, 3.0f, 3.0f);
			return p;
		}

		juce::Path patreonIcon()
		{
			juce::Path p;
			p.addEllipse(8.0f, 2.0f, 14.0f, 14.0f);
			p.addRectangle(2.0f, 2.0f, 4.0f, 20.0f);
			return p;
		}

		// A line drawn with a round pen, in the whole 24 x 24 frame (two hairlines at its sides),
		// so it scales as the filled icons do.
		juce::Path strokedIcon(const juce::Path& _line, const float _width)
		{
			juce::Path p;
			juce::PathStrokeType(_width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath(p, _line);
			p.addRectangle(0.0f, 0.0f, 0.01f, 24.0f);
			p.addRectangle(23.99f, 0.0f, 0.01f, 24.0f);
			return p;
		}

		// A chevron: down opens the drawer, up closes it.
		juce::Path chevronIcon(const bool _down)
		{
			juce::Path line;
			line.startNewSubPath(3.0f, _down ? 8.0f : 16.0f);
			line.lineTo(12.0f, _down ? 17.0f : 7.0f);
			line.lineTo(21.0f, _down ? 8.0f : 16.0f);
			return strokedIcon(line, 3.2f);
		}

		// The power symbol: a ring open at the top, and the line through the gap.
		juce::Path powerIcon()
		{
			juce::Path line;
			line.addCentredArc(12.0f, 13.0f, 9.0f, 9.0f, 0.0f, juce::degreesToRadians(35.0f), juce::degreesToRadians(325.0f), true);
			line.startNewSubPath(12.0f, 1.5f);
			line.lineTo(12.0f, 11.0f);
			return strokedIcon(line, 3.0f);
		}

		juce::Path iconPath(const IconButton::Icon _icon)
		{
			switch(_icon)
			{
			case IconButton::Icon::Settings:	return gearIcon();
			case IconButton::Icon::Report:		return warningIcon();
			case IconButton::Icon::Patreon:		return patreonIcon();
			case IconButton::Icon::ExtrasOpen:	return chevronIcon(true);
			case IconButton::Icon::ExtrasClose:	return chevronIcon(false);
			case IconButton::Icon::Restart:		return powerIcon();
			}
			return {};
		}
	}

	void IconButton::paintButton(juce::Graphics& _g, const bool _over, const bool _down)
	{
		auto r = getLocalBounds().toFloat().reduced(1.0f);
		if(_down)
			r = r.translated(0, 1.0f);
		_g.setColour(juce::Colour(0xff1b1b1e).brighter(_over ? 0.35f : 0.15f));
		_g.fillRoundedRectangle(r, 4.0f);

		const auto p = iconPath(m_icon);
		const auto icon = r.reduced(5.0f);
		_g.setColour(juce::Colour(0xffe8e8f0).withAlpha(isEnabled() ? 1.0f : 0.4f));
		_g.fillPath(p, p.getTransformToScaleToFit(icon, true));
		if(m_icon == Icon::Settings)
		{
			const float scale = std::min(icon.getWidth(), icon.getHeight()) / 24.0f;
			const float d = 7.0f * scale;
			_g.setColour(juce::Colour(0xff1b1b1e).brighter(_over ? 0.35f : 0.15f));
			_g.fillEllipse(icon.getCentreX() - d / 2.0f, icon.getCentreY() - d / 2.0f, d, d);
		}
	}

	namespace
	{
		constexpr float g_detentDegrees = 7.5f;		// 48 detents a turn
		// The most the picture turns in a tick (1/60 s): under half a ridge, or the ridges would
		// seem to turn backwards, as a film's wagon wheels do.
		constexpr float g_maxDegreesPerTick = 2.5f;
	}

	// One detent every 8 pixels of drag, or one per wheel click; the dial turns with it, a few
	// degrees a tick, until it is where the detents put it.
	void DialView::turn(const int _detents)
	{
		if(!_detents)
			return;
		m_mc.turnDial(_detents);
		m_targetAngle += static_cast<float>(_detents) * g_detentDegrees;
		if(!isTimerRunning())
			startTimerHz(60);
	}

	void DialView::timerCallback()
	{
		const float left = m_targetAngle - m_angle;
		if(std::abs(left) < 0.01f)
		{
			m_angle = m_targetAngle;
			stopTimer();
			repaint();
			return;
		}
		// Turned fast, it catches up within a tenth of a second rather than lagging behind.
		const float step = std::min(std::abs(left), std::max(g_maxDegreesPerTick, std::abs(left) / 6.0f));
		m_angle += left > 0 ? step : -step;
		repaint();
	}

	// The knob is round: only it takes the mouse, not the corners of its frame.
	bool DialView::hitTest(const int _x, const int _y)
	{
		const auto area = spriteArea(*this);
		return area.getCentre().getDistanceFrom({static_cast<float>(_x), static_cast<float>(_y)}) < area.getHeight() * 0.5f;
	}

	void DialView::mouseDrag(const juce::MouseEvent& _e)
	{
		const int detents = (m_lastY - _e.y) / 8;
		if(detents)
		{
			m_lastY -= detents * 8;
			turn(detents);
		}
	}

	void DialView::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& _w)
	{
		turn(_w.deltaY > 0 ? 1 : (_w.deltaY < 0 ? -1 : 0));
	}

	// The knob at its angle: the ridges from the loop (where they are within a ridge), and the
	// thumb indent on its face, which goes round with the whole turn. The light stays top left.
	void DialView::paint(juce::Graphics& _g)
	{
		const auto area = spriteArea(*this);
		const float pitch = 360.0f / static_cast<float>(DialRidges);
		const float phase = std::fmod(std::fmod(m_angle, pitch) + pitch, pitch) / pitch;	// 0..1 of a ridge
		skin().dial.draw(_g, juce::roundToInt(phase * static_cast<float>(DialSteps)) % DialSteps, area);

		// The indent at the angle turned, from straight up where it was painted.
		const float scale = area.getWidth() / static_cast<float>(DialFrame);
		const float a = juce::degreesToRadians(m_angle);
		const auto centre = area.getCentre();
		const juce::Point<float> c(centre.x + std::sin(a) * IndentRadius * scale, centre.y - std::cos(a) * IndentRadius * scale);
		skin().dialIndent.draw(_g, 0, {c.x - IndentX * scale, c.y - IndentY * scale, IndentSize * scale, IndentSize * scale});
	}

	// The cap with its pointer; the red ring and its ticks are the background's.
	void KnobLook::drawRotarySlider(juce::Graphics& _g, const int _x, const int _y, const int _w, const int _h, const float _pos, float, float, juce::Slider& _slider)
	{
		const auto& knob = skin().knob;
		const int frame = juce::roundToInt(_pos * static_cast<float>(knob.count() - 1));
		const auto area = _slider.getProperties().contains("spriteW") ? spriteArea(_slider) : juce::Rectangle<int>(_x, _y, _w, _h).toFloat();
		knob.draw(_g, frame, area);

		// Excluded from Random: a small padlock at the knob's lower right.
		if(_slider.getProperties()["randomExcluded"])
		{
			const float r = area.getWidth() * 0.13f;
			const auto badge = juce::Rectangle<float>(2 * r, 2 * r).withCentre({area.getRight() - r, area.getBottom() - r});
			_g.setColour(juce::Colours::black.withAlpha(0.7f));
			_g.fillEllipse(badge);
			const auto body = juce::Rectangle<float>(r * 0.9f, r * 0.7f).withCentre(badge.getCentre().translated(0, r * 0.22f));
			juce::Path shackle;
			shackle.addCentredArc(body.getCentreX(), body.getY(), r * 0.3f, r * 0.36f, 0, -juce::MathConstants<float>::halfPi,
				juce::MathConstants<float>::halfPi, true);
			_g.setColour(juce::Colours::white.withAlpha(0.9f));
			_g.strokePath(shackle, juce::PathStrokeType(r * 0.16f));
			_g.fillRoundedRectangle(body, r * 0.12f);
		}
	}

	// ________________________________________________________________________

	namespace
	{
		// A line in the big display's dots (LcdFont.h), 5 x 7 a character, in cells _cellW wide from
		// _x, _y their top. Only the lit dots: the glass is the artwork's.
		void drawLcdText(juce::Graphics& _g, const juce::String& _line, const float _x, const float _y, const float _cellW, const float _dot)
		{
			const auto& font = lcdFont();
			_g.setColour(juce::Colour(0xff141d06));
			for(int c = 0; c < _line.length(); ++c)
			{
				const auto ch = static_cast<juce::juce_wchar>(_line[c]);
				if(ch <= 0x20 || ch >= 0x80)
					continue;
				const float x0 = _x + static_cast<float>(c) * _cellW + (_cellW - _dot * 5.0f) * 0.5f;
				for(int y = 0; y < 7; ++y)
					for(int x = 0; x < 5; ++x)
						if((font[static_cast<size_t>(ch - 0x20)][static_cast<size_t>(x)] >> y) & 1)
							_g.fillRect(x0 + static_cast<float>(x) * _dot, _y + static_cast<float>(y) * _dot, _dot * 0.86f, _dot * 0.86f);
			}
		}

		// The display's steps, 150 ms each. Scrolling: a character a step, after the start and the
		// end have shown for 10 steps. A flash: shown for 2 steps and blank for 1, twice.
		constexpr int g_tipStepMs = 150, g_tipHoldSteps = 10;
		constexpr int g_flashOnSteps = 2, g_flashPeriod = 3, g_flashSteps = 2 * g_flashPeriod;

		// The floating tooltips' look.
		constexpr float g_tipFontHeight = 12.0f, g_tipCorner = 5.0f;
		constexpr int g_tipPadX = 8, g_tipPadY = 5;

		// The glass of the tooltips and the menus: what is behind them, this blurred (in the
		// panel's units), at a quarter of its size and drawn stretched: a blur this wide at full
		// size would keep them from showing at once.
		constexpr float g_glassBlur = 16.0f;
		constexpr int g_glassDown = 4;

		// _area of _picture blurred, the rest of _picture taken in at its edges. _scale: the
		// picture's pixels to a panel unit. Null when _area is not on it.
		juce::Image blurredGlass(const juce::Image& _picture, const juce::Rectangle<int> _area, const float _scale)
		{
			const float radius = g_glassBlur * _scale;
			const int pad = static_cast<int>(std::ceil(radius)) + 1;
			const auto grab = _area.expanded(pad).getIntersection(_picture.getBounds());
			const auto keep = _area.getIntersection(grab).translated(-grab.getX(), -grab.getY());
			const int w = grab.getWidth() / g_glassDown, h = grab.getHeight() / g_glassDown;
			if(keep.isEmpty() || w <= 0 || h <= 0)
				return {};
			const auto small = _picture.getClippedImage(grab).rescaled(w, h, juce::Graphics::mediumResamplingQuality);
			auto soft = small.createCopy();
			const float r = radius / static_cast<float>(g_glassDown);
			juce::ImageConvolutionKernel blur(2 * static_cast<int>(std::ceil(r)) + 1);
			blur.createGaussianBlur(r);
			blur.applyToImage(soft, small, soft.getBounds());
			const auto k = (keep.toFloat() / static_cast<float>(g_glassDown)).getSmallestIntegerContainer().getIntersection(soft.getBounds());
			return soft.getClippedImage(k);
		}

		// The glass over _area: the blurred picture, then the darkening, in rounded corners.
		void drawGlass(juce::Graphics& _g, const juce::Image& _blurred, const juce::Rectangle<float> _area)
		{
			juce::Path glass;
			glass.addRoundedRectangle(_area, g_tipCorner);
			if(_blurred.isValid())
			{
				juce::Graphics::ScopedSaveState state(_g);
				_g.reduceClipRegion(glass);
				_g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
				_g.drawImage(_blurred, _area);
			}
			_g.setColour(juce::Colours::black.withAlpha(0.4f));
			_g.fillPath(glass);
		}

		juce::TextLayout tipLayout(const juce::String& _tip)
		{
			juce::AttributedString s;
			s.setJustification(juce::Justification::centredLeft);
			s.append(_tip, juce::Font(juce::FontOptions(g_tipFontHeight)), juce::Colours::white);
			juce::TextLayout layout;
			layout.createLayoutWithBalancedLineLengths(s, 400.0f);
			return layout;
		}
	}

	juce::String DelayedTooltips::getTipFor(juce::Component& _c)
	{
		const auto now = juce::Time::getMillisecondCounter();
		if(&_c != m_over)
		{
			m_over = &_c;
			m_overSince = now;
		}
		if(!enabled || now - m_overSince < DelayMs)
			return {};
		return juce::TooltipWindow::getTipFor(_c);
	}

	// As JUCE's own: beside the pointer, towards the middle of the panel.
	juce::Rectangle<int> TooltipLook::getTooltipBounds(const juce::String& _tip, const juce::Point<int> _pos, const juce::Rectangle<int> _parentArea)
	{
		const auto layout = tipLayout(_tip);
		const int w = static_cast<int>(std::ceil(layout.getWidth())) + 2 * g_tipPadX;
		const int h = static_cast<int>(std::ceil(layout.getHeight())) + 2 * g_tipPadY;
		return juce::Rectangle<int>(_pos.x > _parentArea.getCentreX() ? _pos.x - (w + 12) : _pos.x + 24,
			_pos.y > _parentArea.getCentreY() ? _pos.y - (h + 6) : _pos.y + 6, w, h).constrainedWithin(_parentArea);
	}

	void TooltipLook::drawTooltip(juce::Graphics& _g, const juce::String& _tip, const int _w, const int _h)
	{
		if(m_snapshotting)
			return;
		const juce::Rectangle<float> area(0.0f, 0.0f, static_cast<float>(_w), static_cast<float>(_h));

		// What is behind it, blurred: the panel drawn without the tooltip, in the screen's pixels,
		// with a margin for the blur to take in at the edges.
		juce::Image blurred;
		if(auto* panel = m_window.getParentComponent())
		{
			const float scale = _g.getInternalContext().getPhysicalPixelScaleFactor();
			const int margin = static_cast<int>(std::ceil(g_glassBlur)) + 1;
			const auto around = m_window.getBoundsInParent().expanded(margin).getIntersection(panel->getLocalBounds());
			juce::Image behind;
			{
				const juce::ScopedValueSetter<bool> hidden(m_snapshotting, true);
				behind = panel->createComponentSnapshot(around, true, scale);
			}
			const auto inside = m_window.getBoundsInParent().translated(-around.getX(), -around.getY()).toFloat() * scale;
			blurred = blurredGlass(behind, inside.getSmallestIntegerContainer(), scale);
		}
		drawGlass(_g, blurred, area);
		tipLayout(_tip).draw(_g, area.reduced(static_cast<float>(g_tipPadX), static_cast<float>(g_tipPadY)));
	}

	// ________________________________________________________________________
	// Menus

	namespace
	{
		constexpr int g_menuItemH = 22, g_menuHeaderH = 18, g_menuSeparatorH = 9, g_menuPadX = 10, g_menuMarkW = 16;
	}

	// Behind a menu window's items, the first of its children: the panel as it was when the
	// menu opened, blurred, darkened as the tooltips' glass. Clicks go through to the items.
	class MenuLook::Glass : public juce::Component
	{
	public:
		Glass(MenuLook& _look) : m_look(_look) { setInterceptsMouseClicks(false, false); }
		void parentSizeChanged() override
		{
			if(auto* p = getParentComponent())
				setBounds(p->getLocalBounds());
		}
		void resized() override { m_blurred = {}; }
		void paint(juce::Graphics& _g) override
		{
			// Its place on the panel, in the picture's pixels; blurred once, the picture stays.
			if(m_blurred.isNull() && m_look.m_behind.isValid())
			{
				const float s = m_look.m_behindScale;
				const auto onPanel = m_look.m_panel.getLocalArea(this, getLocalBounds());
				m_blurred = blurredGlass(m_look.m_behind, (onPanel.toFloat() * s).getSmallestIntegerContainer(), s);
			}
			drawGlass(_g, m_blurred, getLocalBounds().toFloat());
			// The rules between columns (the CC lists): JUCE draws them on the window, under the
			// glass, so here, in the gap left of each column's items.
			std::set<int> columns;
			for(auto* c : getParentComponent()->getChildren())
				if(c != this && c->getX() > 0)
					columns.insert(c->getX());
			const int gap = m_look.getPopupMenuColumnSeparatorWidthWithOptions({});
			_g.setColour(juce::Colours::white.withAlpha(0.25f));
			for(const int x : columns)
				_g.fillRect(juce::Rectangle<float>(std::floor(static_cast<float>(x) - gap * 0.5f), 0.0f, 1.0f, static_cast<float>(getHeight())).reduced(0.0f, gap / 2.0f));
		}
	private:
		MenuLook& m_look;
		juce::Image m_blurred;
	};

	MenuLook::MenuLook(juce::Component& _panel) : m_panel(_panel)
	{
		// See-through windows, so the glass shows; the items draw their own text.
		setColour(juce::PopupMenu::backgroundColourId, juce::Colours::transparentBlack);
		setColour(juce::PopupMenu::textColourId, juce::Colours::white);
	}

	MenuLook::~MenuLook() = default;

	void MenuLook::capture()
	{
		m_behindScale = juce::Component::getApproximateScaleFactorForComponent(&m_panel);
		m_behind = m_panel.createComponentSnapshot(m_panel.getLocalBounds(), true, m_behindScale);
	}

	void MenuLook::preparePopupMenuWindow(juce::Component& _window)
	{
		m_glasses.erase(std::remove_if(m_glasses.begin(), m_glasses.end(),
			[](const std::unique_ptr<Glass>& _g) { return _g->getParentComponent() == nullptr; }), m_glasses.end());
		auto& glass = *m_glasses.emplace_back(std::make_unique<Glass>(*this));
		_window.addAndMakeVisible(glass, 0);
		glass.setBounds(_window.getLocalBounds());
	}

	juce::Font MenuLook::getPopupMenuFont()
	{
		return juce::FontOptions(g_tipFontHeight);	// the tooltips' size
	}

	void MenuLook::getIdealPopupMenuItemSizeWithOptions(const juce::String& _text, const bool _separator, int,
		int& _w, int& _h, const juce::PopupMenu::Options&)
	{
		_h = _separator ? g_menuSeparatorH : g_menuItemH;
		// The CC lists' items are all as wide as the last CC, with no room for a submenu's arrow, so
		// the three lists are the same size and open the same way beside the menu.
		const bool cc = _text.startsWith("CC ") && _text.substring(3).containsOnly("0123456789");
		const auto text = cc ? "CC " + juce::String(g_lastControl) : _text;
		_w = static_cast<int>(std::ceil(juce::GlyphArrangement::getStringWidth(getPopupMenuFont(), text))) + 2 * g_menuPadX + (cc ? 1 : 2) * g_menuMarkW
			+ (cc ? 4 : 0);	// the last CC whole, never cut to "..."
	}

	// The gap between a menu's columns (the CC lists), where the glass draws a rule.
	int MenuLook::getPopupMenuColumnSeparatorWidthWithOptions(const juce::PopupMenu::Options&)
	{
		return g_menuPadX;
	}

	void MenuLook::drawPopupMenuItemWithOptions(juce::Graphics& _g, const juce::Rectangle<int>& _area, const bool _highlighted,
		const juce::PopupMenu::Item& _item, const juce::PopupMenu::Options&)
	{
		auto r = _area.toFloat();
		if(_item.isSeparator)
		{
			_g.setColour(juce::Colours::white.withAlpha(0.25f));
			_g.fillRect(r.reduced(static_cast<float>(g_menuPadX) * 0.5f, 0.0f).withSizeKeepingCentre(r.getWidth() - g_menuPadX, 1.0f));
			return;
		}
		if(_highlighted && _item.isEnabled)
		{
			_g.setColour(juce::Colours::white.withAlpha(0.18f));
			_g.fillRoundedRectangle(r, g_tipCorner);	// edge to edge: the first and last meet the glass's corners
		}
		const auto text = juce::Colours::white.withAlpha(_item.isEnabled ? 1.0f : 0.4f);
		_g.setColour(text);
		r.removeFromLeft(static_cast<float>(g_menuPadX));
		const auto mark = r.removeFromLeft(static_cast<float>(g_menuMarkW));
		if(_item.isTicked)
		{
			const auto c = mark.withSizeKeepingCentre(8.0f, 8.0f);
			juce::Path tick;
			tick.startNewSubPath(c.getX(), c.getCentreY());
			tick.lineTo(c.getX() + c.getWidth() * 0.4f, c.getBottom());
			tick.lineTo(c.getRight(), c.getY());
			_g.strokePath(tick, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
		}
		r.removeFromRight(static_cast<float>(g_menuPadX));
		if(_item.subMenu != nullptr)
		{
			// At the right of its column, as far from the text as the column allows.
			const auto c = r.removeFromRight(static_cast<float>(g_menuMarkW)).removeFromRight(4.0f).withSizeKeepingCentre(4.0f, 8.0f);
			juce::Path arrow;
			arrow.startNewSubPath(c.getX(), c.getY());
			arrow.lineTo(c.getRight(), c.getCentreY());
			arrow.lineTo(c.getX(), c.getBottom());
			_g.strokePath(arrow, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
		}
		_g.setFont(getPopupMenuFont());
		_g.drawText(_item.text, r, juce::Justification::centredLeft, true);
	}

	// Shorter than an item, where JUCE makes it half as tall again; as wide as its capitals.
	void MenuLook::getIdealPopupMenuSectionHeaderSizeWithOptions(const juce::String& _text, const int _standardHeight, int& _w, int& _h,
		const juce::PopupMenu::Options& _options)
	{
		getIdealPopupMenuItemSizeWithOptions(_text.toUpperCase(), false, _standardHeight, _w, _h, _options);
		_h = g_menuHeaderH;
	}

	void MenuLook::drawPopupMenuSectionHeaderWithOptions(juce::Graphics& _g, const juce::Rectangle<int>& _area,
		const juce::String& _name, const juce::PopupMenu::Options&)
	{
		// On a darker band, so it reads over a busy panel. It is the menu's top: its top corners
		// are the glass's.
		const auto band = _area.toFloat();
		juce::Path shade;
		shade.addRoundedRectangle(band.getX(), band.getY(), band.getWidth(), band.getHeight(), g_tipCorner, g_tipCorner, true, true, false, false);
		_g.setColour(juce::Colours::black.withAlpha(0.45f));
		_g.fillPath(shade);
		_g.setColour(juce::Colours::white.withAlpha(0.85f));
		const auto font = getPopupMenuFont();
		_g.setFont(font.withHeight(font.getHeight() - 1.0f).boldened());	// a little smaller: capitals, bold
		_g.drawText(_name.toUpperCase(), _area.withTrimmedLeft(g_menuPadX), juce::Justification::centredLeft, true);
	}

	void setLcdTip(juce::Component& _c, const juce::String& _tip)
	{
		_c.getProperties().set("lcdTip", _tip);
	}

	void TipDisplay::flash(const juce::String& _text)
	{
		m_flash = _text;
		m_flashSteps = g_flashSteps;
		updateTimer();
		repaint();
	}

	void TipDisplay::set(const juce::String& _tip)
	{
		if(_tip == m_tip)
			return;
		m_tip = _tip;
		if(_tip.isEmpty() && m_text.isNotEmpty() && isShowing())
		{
			// The mouse left: what it showed stays a moment, then fades out.
			m_leftAt = -1.0;
			m_leaving.emplace(this, [this](const double _now) { leave(_now); });
			return;
		}
		m_leaving.reset();
		m_shown = 1.0f;
		m_text = _tip.upToFirstOccurrenceOf("\t", false, false).trimEnd();
		m_value = _tip.fromFirstOccurrenceOf("\t", false, false).trim();
		m_scroll = m_ticks = 0;
		updateTimer();
		repaint();
	}

	void TipDisplay::leave(const double _now)
	{
		if(m_leftAt < 0)
			m_leftAt = _now;
		const double ms = (_now - m_leftAt) * 1000.0 - LingerMs;
		if(ms <= 0)
			return;
		m_shown = static_cast<float>(std::max(0.0, 1.0 - ms / FadeMs));
		if(m_shown <= 0.0f)
		{
			m_text = m_value = {};
			m_shown = 1.0f;
			updateTimer();
		}
		repaint();
		if(m_text.isEmpty())
			m_leaving.reset();	// last: this callback belongs to it
	}

	bool TipDisplay::scrolls() const
	{
		return m_value.isEmpty() && m_text.length() > g_tipCols;
	}

	void TipDisplay::updateTimer()
	{
		if(m_flashSteps > 0 || scrolls())
			startTimer(g_tipStepMs);
		else
			stopTimer();
	}

	// A flash goes first; the scrolling waits for it.
	void TipDisplay::timerCallback()
	{
		repaint();
		if(m_flashSteps > 0)
		{
			if(--m_flashSteps == 0)
				updateTimer();
			return;
		}
		const int end = m_text.length() - g_tipCols;
		++m_ticks;
		if(m_scroll == 0 && m_ticks < g_tipHoldSteps)
			return;
		if(m_scroll < end)
			++m_scroll;
		else if(m_ticks >= end + 2 * g_tipHoldSteps)
			m_scroll = m_ticks = 0;
	}

	juce::String TipDisplay::line() const
	{
		if(m_flashSteps > 0)
			return (g_flashSteps - m_flashSteps) % g_flashPeriod < g_flashOnSteps ? m_flash.substring(0, g_tipCols) : juce::String();
		if(m_value.isEmpty())
			return m_text.substring(m_scroll, m_scroll + g_tipCols);
		// The value whole at the right, the description cut short before it if it must be.
		const int room = std::max(0, g_tipCols - m_value.length() - 1);
		return m_text.substring(0, room).trimEnd().paddedRight(' ', g_tipCols - m_value.length()) + m_value;
	}

	void TipDisplay::paint(juce::Graphics& _g)
	{
		const auto r = spriteArea(*this);
		const float dot = g_tipDot * r.getWidth() / g_tipW, cell = dot * 6.0f;
		// Fading out after the mouse left (not a flash, which blinks over it at full strength).
		const bool fading = m_shown < 1.0f && m_flashSteps == 0;
		if(fading)
			_g.beginTransparencyLayer(m_shown);
		drawLcdText(_g, line(), r.getCentreX() - cell * g_tipCols * 0.5f, r.getCentreY() - dot * 3.5f, cell, dot);
		if(fading)
			_g.endTransparencyLayer();
	}

	void KnobDisplay::set(const g1::KnobInfo& _info, const bool _hz)
	{
		const juce::String top = _info.assigned ? juce::String(_info.moduleName) : juce::String();
		juce::String bottom = _info.assigned ? juce::String(_info.paramName) : juce::String();
		// The value as the editor reads it ("Sine", "1.25kHz"), without spaces: there are 11 characters.
		juce::String value = _info.assigned ? juce::String(knobValue(_info, _hz)).removeCharacters(" ") : juce::String();
		const auto t = value.isEmpty() ? top : top.substring(0, 10 - value.length()).paddedRight(' ', 11 - value.length()) + value;
		const bool switchable = _info.assigned && g1::hasHzReading(_info.type, _info.param);
		if(switchable != m_switchable)
		{
			m_switchable = switchable;
			setTooltip(switchable ? "Click: Toggle Pitch / Hz" : juce::String());
		}
		const bool snap = std::exchange(m_snap, !isShowing());
		if(_info.assigned != m_assigned || snap)
		{
			m_assigned = _info.assigned;
			if(!snap)
			{
				m_fadeLast = -1.0;
				if(!m_fade)
					m_fade.emplace(this, [this](const double _now) { fade(_now); });
			}
			else
			{
				m_fade.reset();
				m_lit = m_assigned ? 1.0f : 0.0f;
				if(std::exchange(m_pulseEnding, false))
					m_pulse = -1.0f;	// its fade went with the rest
			}
			repaint();
		}
		if(!_info.assigned || (t == m_top && bottom == m_bottom))
			return;
		m_top = t;
		m_bottom = bottom;
		repaint();
	}

	void KnobDisplay::setPulse(const float _level)
	{
		if(_level >= 0.0f || !isShowing())
		{
			m_pulseEnding = false;
			if(_level != m_pulse)
			{
				m_pulse = _level;
				repaint();
			}
			return;
		}
		if(m_pulse < 0.0f || m_pulseEnding)
			return;
		m_pulseEnding = true;
		m_fadeLast = -1.0;
		if(!m_fade)
			m_fade.emplace(this, [this](const double _now) { fade(_now); });
	}

	// A frame of the light's fade (on or off), and of the pulse's way back up.
	void KnobDisplay::fade(const double _now)
	{
		const double dt = m_fadeLast < 0 ? 1.0 / 60.0 : std::clamp(_now - m_fadeLast, 0.0, 0.1);
		m_fadeLast = _now;
		const float step = static_cast<float>(dt / FadeSeconds);
		m_lit = m_assigned ? std::min(1.0f, m_lit + step) : std::max(0.0f, m_lit - step);
		if(m_pulseEnding)
		{
			m_pulse = std::min(1.0f, m_pulse + static_cast<float>(dt / PulseEndSeconds));
			if(m_pulse >= 1.0f)
			{
				m_pulse = -1.0f;
				m_pulseEnding = false;
			}
		}
		repaint();
		if(m_lit == (m_assigned ? 1.0f : 0.0f) && !m_pulseEnding)
			m_fade.reset();
	}

	void KnobDisplay::mouseUp(const juce::MouseEvent& _e)
	{
		if(m_switchable && onClick && !_e.mods.isPopupMenu() && getLocalBounds().contains(_e.getPosition()))
			onClick();
	}

	void KnobDisplay::paint(juce::Graphics& _g)
	{
		const auto r = spriteArea(*this);
		// MIDI Learn's pulse dims the light down to g_pulseLow and back.
		const float lit = m_pulse < 0 ? m_lit : m_lit * (g_pulseLow + (1.0f - g_pulseLow) * m_pulse);
		if(lit < 1.0f)
			skin().smallLcdDark.draw(_g, 0, r);
		if(lit <= 0.0f)
			return;	// unlit: the knob moves nothing
		// Lit, or on its way: the light and its words over the dark glass, as bright as it is lit.
		const bool fading = lit < 1.0f;
		if(fading)
			_g.beginTransparencyLayer(lit);
		skin().smallLcd.draw(_g, 0, r);
		const auto glass = r.withSizeKeepingCentre(r.getWidth() * g_knobLcdGlassW / g_knobLcdW, r.getHeight() * g_knobLcdGlassH / g_knobLcdH);
		const float cellW = glass.getWidth() / g_knobLcdCols, cellH = glass.getHeight() / g_knobLcdRows;
		const float dot = g_knobLcdDot * r.getWidth() / g_knobLcdW;
		const juce::String lines[g_knobLcdRows] = {m_top, m_bottom};
		for(int row = 0; row < g_knobLcdRows; ++row)
			drawLcdText(_g, lines[row].substring(0, g_knobLcdCols), glass.getX(), glass.getY() + static_cast<float>(row) * cellH + (cellH - dot * 7.0f) * 0.5f, cellW, dot);
		if(fading)
			_g.endTransparencyLayer();
	}

	Panel::Panel(PanelHost& _host) : m_host(_host), m_mc(_host.mc()), m_lcd(_host.mc().getLcd()), m_dial(_host.mc()), m_synthView(_host.synthSettings()), m_presetsView(_host.presets(), [this] { return activeSlot(); }), m_knobMap(_host.mc())
	{
		addAndMakeVisible(m_lcd);
		addAndMakeVisible(m_dial);
		addAndMakeVisible(m_tip);
		m_tooltips.setOpaque(false);	// rounded, over the panel blurred
		m_tooltips.setLookAndFeel(&m_tooltipLook);

		// Each knob starts where the G1's ADC says it is: the G1 is already running (and in the
		// plugin, the editor comes and goes), so writing a position here would be turning it.
		// _turnedAt, if given, keeps when the window last turned it (updateKnobs).
		auto setupKnob = [this](juce::Slider& _s, const uint8_t _adc, const juce::String& _tip, juce::uint32* _turnedAt)
		{
			_s.setLookAndFeel(&m_knobLook);
			_s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
			_s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
			_s.setRange(0, 255, 1);
			_s.setRotaryParameters(juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
			setLcdTip(_s, _tip);
			_s.setValue(m_mc.adc(_adc), juce::dontSendNotification);
			_s.onValueChange = [this, &_s, _adc, _turnedAt]
			{
				m_mc.setAdc(_adc, static_cast<uint8_t>(_s.getValue()));
				if(_turnedAt)
					*_turnedAt = juce::Time::getMillisecondCounter();
			};
			addAndMakeVisible(_s);
		};
		setupKnob(m_volume, VolumeAdc, "Master Volume", nullptr);
		for(size_t i = 0; i < m_knobs.size(); ++i)
		{
			setupKnob(m_knobs[i], g_knobAdc[i], "Knob " + juce::String(static_cast<int>(i + 1)), &m_knobTurnedAt[i]);
			m_knobs[i].addMouseListener(&m_knobMenu, false);
			m_knobLeds[i] = &addLed({static_cast<int>(i % 3), 1 + static_cast<int>(i / 3)});
		}
		m_volume.addMouseListener(&m_knobMenu, false);	// for MIDI Learn: taking them by hand ends it
		m_dial.addMouseListener(&m_knobMenu, false);

		m_midiLed = &addLed({});
		m_panelSplitLed = &addLed(g_panelSplitLed);
		m_panelSplit = &addButton("Panel Split", g_btnPanelSplit);
		m_panelSplit->setLatchable(false);	// a toggle: held, it does nothing more
		m_find = &addButton("Find", g_btnFind);
		m_octDown = &addButton("Oct Down", g_btnOctDown);
		m_octUp = &addButton("Oct Up", g_btnOctUp);
		for(auto* b : {m_octDown, m_octUp})
			b->setLatchable(false);	// a step each press: held, it does nothing more
		for(auto& led : m_octLeds)
			led = &addLed({});	// lit by the window from the active slot's shift (timerCallback)
		showOctaveShift();

		const char* modes[] = {"Store", "System", "Edit", "Patch/Load"};
		const MatrixBit modeBits[] = {g_btnStore, g_btnSystem, g_btnEdit, g_btnPatchLoad};
		for(size_t i = 0; i < 4; ++i)
		{
			m_modeButtons[i] = &addButton(modes[i], modeBits[i]);
			m_modeLeds[i] = &addLed(g_modeLeds[i]);
		}
		// The mode keys act on the press: held, they change nothing (the manual, NOTES.md)
		for(auto* b : m_modeButtons)
			b->setLatchable(false);
		const char* slots[] = {"A", "B", "C", "D"};
		const MatrixBit slotBits[] = {g_btnA, g_btnB, g_btnC, g_btnD};
		for(size_t i = 0; i < 4; ++i)
		{
			m_slotButtons[i] = &addButton(slots[i], slotBits[i]);
			setLcdTip(*m_slotButtons[i], juce::String("Slot ") + slots[i]);
			m_slotLeds[i] = &addLed(g_slotLeds[i]);
		}
		m_assign = &addButton("Assign / Morph", g_btnAssign, PanelButton::Shape::Tilted);
		m_assign->setTooltip("Right click: hold it down\nUse in Edit Mode\nHeld: Turn a knob to assign it\nShift + Held: Rotary Dial sets the morph range\n(on a parameter in a morph group)");
		m_shift = &addButton("Shift", g_btnShift);
		m_shiftNames = {
			{m_find, [](const bool _shift) { return juce::String(_shift ? "Panic" : "Find"); }},
			{m_modeButtons[0], [this](const bool _shift) { return storeName(_shift); }},
			// Assign and Morph only do something in Edit mode (NOTES.md): elsewhere, nothing to say.
			{m_assign, [this](const bool _shift) { return m_mode != Mode::Edit ? juce::String() : juce::String(_shift ? "Morph" : "Assign"); }},
			{m_modeButtons[3], [](const bool _shift) { return juce::String(_shift ? "Random Knobs" : "Patch/Load"); }}};
		// Shift + Patch/Load is the extras' Random: the OS has nothing of its own there (it asks
		// Load? as without Shift), so the G1 does not see that press. Shift stays held, for
		// another Random or another key.
		m_modeButtons[3]->takesPress = [this]
		{
			if(!m_shift->isPressed())
				return false;
			randomizeKnobs();
			return true;
		};
		m_nav[0] = &addButton("Up", g_btnUp, PanelButton::Shape::Tall);
		m_nav[1] = &addButton("Left", g_btnLeft);
		m_nav[2] = &addButton("Right", g_btnRight);
		m_nav[3] = &addButton("Down", g_btnDown, PanelButton::Shape::Tall);
		for(auto* nav : m_nav)
			nav->setAutoRepeat(true);	// their texts follow the mode: updateLcdTips

		m_status.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain));
		m_status.setColour(juce::Label::textColourId, juce::Colours::white);
		addAndMakeVisible(m_status);

		// Not on the hardware: what the host lets the user choose (in the window, the audio driver,
		// the level and the raw MIDI card instead of only the G1_* variables).
		m_settings.setTooltip(m_host.settingsTooltip());
		m_settings.onClick = [this] { m_settingsCard.open(*this, FaceHeight, juce::Rectangle<int>(0, 0, getWidth(), FaceHeight), "Emulator Settings", m_host.createSettings()); };
		addAndMakeVisible(m_settings);

		// Also not on the hardware: a new GitHub issue with what we always have to ask for.
		m_report.setTooltip("Open a new issue on GitHub, with this build and setup filled in");
		m_report.onClick = [this] { reportIssue(); };
		addAndMakeVisible(m_report);

		m_patreon.setTooltip("Support G1-Emu and Animatek NME on Patreon");
		m_patreon.onClick = [] { juce::URL("https://www.patreon.com/c/animatek").launchInDefaultBrowser(); };
		addAndMakeVisible(m_patreon);

		m_extras.onClick = [this]
		{
			setExtrasOpen(!m_extrasOpen, true);
			m_host.setExtrasOpen(m_extrasOpen);
		};
		addAndMakeVisible(m_extras);
		m_drawerClip.setInterceptsMouseClicks(false, true);
		m_drawerClip.addAndMakeVisible(m_drawer);
		addChildComponent(m_drawerClip);

		// Random: each of the 18 knobs to a value of its own, as if turned by hand. What it
		// changes is whatever the patch has assigned to them; knobs with nothing assigned do nothing.
		// Out of the extras for now: Shift + Patch/Load does it on the panel (randomizeKnobs).
		// m_random.setTooltip("Turn the 18 knobs to random positions (double click: back to the patch's values)");
		// m_random.onSingleClick = [this] { randomizeKnobs(); };
		// m_random.onDoubleClick = [this] { restoreKnobs(); };
		// m_drawer.addAndMakeVisible(m_random);

		m_displaysToggle.setTooltip("Show above each knob the module and parameter it moves");
		m_displaysToggle.setColour(juce::ToggleButton::textColourId, g_textLight);
		m_displaysToggle.onClick = [this]
		{
			setKnobDisplays(m_displaysToggle.getToggleState());
			m_host.setKnobDisplays(m_displaysToggle.getToggleState());
		};
		m_drawer.addAndMakeVisible(m_displaysToggle);
		for(uint32_t k = 0; k < 18; ++k)
		{
			// A click switches a pitch between a note and Hz, as the editor's display box does;
			// every knob on the same module's pitch follows.
			m_knobDisplays[k].onClick = [this, k]
			{
				if(m_clickEndedLearn)
					return;
				const auto info = m_knobMap.read(k);
				const auto key = pitchKey(info);
				if(!m_hzPitches.erase(key))
					m_hzPitches.insert(key);
				m_knobDisplays[k].set(info, showsHz(info));
			};
			addChildComponent(m_knobDisplays[k]);
		}
		setKnobDisplays(m_host.knobDisplays());

		m_tipsToggle.setTooltip("What each control can do, beside the mouse");
		m_tipsToggle.setColour(juce::ToggleButton::textColourId, g_textLight);
		m_tipsToggle.setToggleState(m_host.tooltips(), juce::dontSendNotification);
		m_tooltips.enabled = m_host.tooltips();
		m_tipsToggle.onClick = [this]
		{
			m_tooltips.enabled = m_tipsToggle.getToggleState();
			if(!m_tooltips.enabled)
				m_tooltips.hideTip();
			m_host.setTooltips(m_tooltips.enabled);
		};
		m_drawer.addAndMakeVisible(m_tipsToggle);
		updateRandomExcluded();

		// G1-Mods' panel functions: shown only with an OS that has them (timerCallback).
		m_pfRandom.setTooltip("The active slot's next random, a mutation as NME's Mutator: Random N is always the same of the same patch (key R; on the panel: Assign + Up; Shift + Assign jumps to any)");
		m_pfRandom.onClick = [this] { panelFunction(0, -1); };
		m_pfUndo.setTooltip("The random before; Random 0 is the patch as it was (key Z; on the panel: Assign + Down)");
		m_pfUndo.onClick = [this] { panelFunction(3, -1); };
		for(int i = 0; i < 4; ++i)
		{
			auto& b = m_pfVars[static_cast<size_t>(i)];
			const juce::String letter = juce::String::charToString(static_cast<juce::juce_wchar>('A' + i));
			b.setButtonText(letter);
			b.setTooltip("Variation " + letter + ": click to recall it (key " + juce::String(i + 1) + "), Ctrl + click to store it (Ctrl + " +
				juce::String(i + 1) + "; on the panel: Assign + Right or Left, then " + letter + ")");
			b.onClick = [this, i] { panelFunction(juce::ModifierKeys::getCurrentModifiers().isCommandDown() ? 1 : 2, i); };
		}
		for(auto* b : std::initializer_list<juce::Component*>{&m_pfRandom, &m_pfUndo, &m_pfVars[0], &m_pfVars[1], &m_pfVars[2], &m_pfVars[3]})
		{
			b->setWantsKeyboardFocus(false);
			m_drawer.addChildComponent(*b);
		}

		m_followToggle.setTooltip("Show each knob where the patch's value puts it, instead of where it was last turned");
		m_followToggle.setColour(juce::ToggleButton::textColourId, g_textLight);
		m_followToggle.setToggleState(m_host.knobFollowsPatch(), juce::dontSendNotification);
		m_followToggle.onClick = [this] { m_host.setKnobFollowsPatch(m_followToggle.getToggleState()); };
		m_drawer.addAndMakeVisible(m_followToggle);

		m_presetsPage.setTooltip("The synth's banks and programs (in development); press again for the panel");
		m_presetsPage.onClick = [this] { showPresets(!m_presetsView.isOpen()); };
		setLcdTip(m_presetsPage, "Presets");
		m_settingsPage.setTooltip("The slots' MIDI channels, the clock and the other settings of the whole G1; press again for the panel");
		m_settingsPage.onClick = [this] { showSynthSettings(!m_synthView.isOpen()); };
		setLcdTip(m_settingsPage, "Settings");
		for(auto* c : std::initializer_list<juce::Component*>{&m_presetsPage, &m_settingsPage, &m_presetsLed, &m_settingsLed})
			addAndMakeVisible(*c);

		// The power switch, where the host can work it: a G1 that hangs comes back without
		// closing G1-Emu. Asked first, since what is in the slots and not stored is lost.
		m_restart.setTooltip("Restart the G1");
		m_restart.onClick = [this]
		{
			m_confirm.open(*this, FaceHeight, sk(0, g_sectionsTop, 3000, 1238 - g_sectionsTop), "Restart the G1?",
				m_host.restartNote(), "Restart", [this] { m_host.restart(); });
		};
		if(m_host.canRestart())
			m_drawer.addAndMakeVisible(m_restart);
		m_confirm.onClose = [this]
		{
			m_learn.asking = false;
			grabKeyboardFocus();
		};
		addChildComponent(m_confirm);

		m_about.setTooltip("About G1-Emu: who made it, its licenses, and Animatek NME");
		m_about.onClick = [this] { m_aboutView.open(*this, FaceHeight, juce::Rectangle<int>(0, 0, getWidth(), FaceHeight)); };
		m_drawer.addAndMakeVisible(m_about);
		m_scope.setTooltip("An oscilloscope on the outputs, and a probe on any cable cell of a DSP");
		m_scope.onClick = [this] { m_host.openScope(); };
		if(m_host.canScope())
			m_drawer.addAndMakeVisible(m_scope);
		m_aboutView.onClose = [this] { grabKeyboardFocus(); };
		addChildComponent(m_aboutView);
		m_settingsCard.onClose = [this] { grabKeyboardFocus(); };
		addChildComponent(m_settingsCard);
		m_synthView.selectedControllers = [this] { return m_host.selectedControllers(); };
		m_synthView.setSelectedControllers = [this](const bool _on) { m_host.setSelectedControllers(_on); };
		m_synthView.octaveShift = [this] { return m_host.octaveShift(); };
		m_synthView.setOctaveShift = [this](const bool _on) { m_host.setOctaveShift(_on); showOctaveShift(); };
		m_synthView.onClose = [this]
		{
			m_settingsLed.setOn(false);
			grabKeyboardFocus();
		};
		addChildComponent(m_synthView);
		m_presetsView.onClose = [this]
		{
			m_presetsLed.setOn(false);
			grabKeyboardFocus();
		};
		m_presetsView.setHideEmpty(m_host.presetsHideEmpty());
		m_presetsView.onHideEmptyChanged = [this](const bool _on) { m_host.setPresetsHideEmpty(_on); };
		addChildComponent(m_presetsView);

		setExtrasOpen(m_host.extrasOpen());

		// The computer's keyboard holds what a mouse cannot: Shift, and A-D together. The keys
		// reach the panel when it has the focus, which a click anywhere on it gives it.
		setWantsKeyboardFocus(true);
		addMouseListener(this, true);
		startTimerHz(30);
	}

	Panel::~Panel()
	{
		m_tooltips.setLookAndFeel(nullptr);
		m_volume.setLookAndFeel(nullptr);
		for(auto& k : m_knobs)
		{
			k.setLookAndFeel(nullptr);
			k.removeMouseListener(&m_knobMenu);
		}
	}

	PanelButton& Panel::addButton(const juce::String& _name, const MatrixBit _bit, const PanelButton::Shape _shape)
	{
		m_buttons.push_back(std::make_unique<PanelButton>(_name, m_mc, _bit, _shape));
		auto& b = *m_buttons.back();
		b.onPress = [this, &b] { buttonPressed(b); };
		b.onRelease = [this, &b] { buttonReleased(b); };
		addAndMakeVisible(b);
		return b;
	}

	void Panel::buttonPressed(PanelButton& _b)
	{
		// The OS tells no one of a patch stored from the panel (Store, then Store again to confirm):
		// the Presets page reads its bank again once the store has had time to be written.
		if(&_b == m_modeButtons[0] && !m_shift->isPressed() && m_presetsView.isOpen())
			juce::Timer::callAfterDelay(g_storeRereadMs, [panel = juce::Component::SafePointer<Panel>(this)]
			{
				if(panel != nullptr && panel->m_presetsView.isOpen())
					panel->m_presetsView.refresh();
			});
		if(&_b == m_shift || !m_shift->isPressed())
			return;
		m_shiftUsed = !_b.wasTaken();	// what the window takes (Random) leaves Shift held
		// Not Morph: it is held while the dial sets the range, a flash would only be in the way.
		for(const auto& s : m_shiftNames)
			if(const auto name = s.name(true); s.button == &_b && s.button != m_assign && name.isNotEmpty())
				m_tip.flash(name);
	}

	// Store asks "Store?" in Patch/Load mode only; Shift + Store saves the synth settings there
	// and in System. In Edit the OS ignores both (NOTES.md, "What each button does").
	juce::String Panel::storeName(const bool _shift) const
	{
		if(_shift)
			return m_mode == Mode::Patch || m_mode == Mode::System ? "Save Synth. Settings" : "";
		return m_mode == Mode::Patch ? "Store Patch" : "";
	}

	bool Panel::ledLit(const MatrixBit _bit) const
	{
		return !(m_mc.ledRow(static_cast<uint32_t>(_bit.row)) & (1u << _bit.bit));	// active low
	}

	// A mode LED counts as lit for a while after it was seen lit: in a prompt (Load?) it blinks.
	// Edit and System win over Patch/Load, Store's LED is not a mode of its own (Store? is asked
	// from Patch/Load, whose LED stays lit).
	void Panel::updateMode()
	{
		constexpr juce::uint32 holdMs = 600;
		const auto now = juce::Time::getMillisecondCounter();
		for(size_t i = 0; i < 4; ++i)
			if(ledLit(g_modeLeds[i]))
				m_modeLitAt[i] = now;
		const auto lit = [&](const size_t _i) { return m_modeLitAt[_i] != 0 && now - m_modeLitAt[_i] < holdMs; };
		m_mode = lit(2) ? Mode::Edit : lit(1) ? Mode::System : lit(3) ? Mode::Patch : Mode::Other;
	}

	void Panel::buttonReleased(PanelButton& _b)
	{
		if(&_b == m_shift || !std::exchange(m_shiftUsed, false))
			return;
		// In Edit mode Shift with the navigator walks from module to module, as many steps as
		// wanted with Shift held all along (NOTES.md, "The panel"): it stays down.
		updateMode();
		if(m_mode == Mode::Edit && std::find(m_nav.begin(), m_nav.end(), &_b) != m_nav.end())
			return;
		// The slot buttons take Shift one after the other (Shift, A, B: both slots' voices), so it
		// stays down for them. The OS still wants it pressed again for the next key: it gets that.
		if(std::find(m_slotButtons.begin(), m_slotButtons.end(), &_b) != m_slotButtons.end())
			return m_shift->pressAgain(g_repeatUpMs);
		if(m_shiftKey)
			m_shiftSpent = true;
		m_shift->unlatch();
		updateHeldKeys();
	}

	LedView& Panel::addLed(const MatrixBit _bit)
	{
		m_leds.push_back(std::make_unique<LedView>());
		addAndMakeVisible(*m_leds.back());
		if(_bit.known())
			m_ledMap.emplace_back(m_leds.back().get(), _bit);
		return *m_leds.back();
	}

	// The background carries the faceplate with every label, the knobs' red rings and the
	// display's frame; the rest are sprites over it.
	void Panel::paint(juce::Graphics& _g)
	{
		_g.fillAll(g_face);
		const auto& s = *m_skin;
		s.background.draw(_g, 0, {0.0f, 0.0f, static_cast<float>(Width), 1238.0f * SkinScale});
		(m_octaveShown ? s.octaveShift : s.octaveShiftOff).draw(_g, 0, skf(g_octaveShiftX, g_octaveShiftY, 235, 99));
		s.dialShadow.draw(_g, 0, skf(g_dialX - 136.5f, g_dialY + 8.0f - 124.5f, 289, 289));
		// Under each knob, the shadow's disk under the cap: only its soft edge shows, down and right.
		const auto shadowAt = [&](const Centre _c) { s.knobShadow.draw(_g, 0, skf(_c.x - 33, _c.y - 33, 100, 101)); };
		shadowAt(g_masterKnob);
		for(const auto& c : g_knobs)
			shadowAt(c);

		// A modified OS (one that says another version than Clavia's 3.03) gets a sticker by the
		// logo, stuck on a little askew, as one would on a real synth.
		if(m_osModified)
		{
			const auto r = skf(300, 960, 220, 104);
			juce::Graphics::ScopedSaveState state(_g);
			_g.addTransform(juce::AffineTransform::rotation(-0.10f, r.getCentreX(), r.getCentreY()));
			_g.setColour(juce::Colours::black.withAlpha(0.35f));
			_g.fillRoundedRectangle(r.translated(2.0f, 3.0f), 6.0f);
			_g.setColour(juce::Colours::white);
			_g.fillRoundedRectangle(r, 6.0f);
			const auto inner = r.reduced(3.0f);
			_g.setColour(juce::Colour(0xffffcc00));
			_g.fillRoundedRectangle(inner, 4.0f);
			_g.setColour(juce::Colour(0xff1a1a1a));
			_g.drawRoundedRectangle(inner.reduced(2.0f), 3.0f, 1.5f);
			_g.setFont(juce::FontOptions(inner.getHeight() * 0.62f, juce::Font::bold));
			_g.drawText("MOD", inner, juce::Justification::centred, false);
		}
	}

	void ExtrasDrawer::paint(juce::Graphics& _g)
	{
		const auto tray = getLocalBounds().toFloat().reduced(12.0f, 0.0f).withTrimmedTop(5.0f).withTrimmedBottom(7.0f);
		_g.setColour(g_face.brighter(0.15f));
		_g.fillRoundedRectangle(tray, 10.0f);
		_g.setColour(g_textLight);
		_g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
		_g.drawText("EXTRAS", tray.toNearestInt().withWidth(110), juce::Justification::centred, false);
	}

	void Panel::resized()
	{
		// Everything in the background's pixels: a sprite's whole frame, centred where the
		// reference image has it.
		auto knobAt = [](const Centre _c) { return skf(_c.x - 56, _c.y - 56, 113, 113); };
		auto ledAt = [](const float _x, const float _y) { return skf(_x - 35, _y - 35, 70, 70); };
		auto wideAt = [](const float _x, const float _y) { return skf(_x - 36, _y - 23, 180, 90); };	// by the button's top left
		auto tallAt = [](const float _x, const float _y) { return skf(_x - 21, _y - 36, 90, 180); };

		// Left column
		place(m_volume, knobAt(g_masterKnob));
		place(*m_panelSplitLed, ledAt(142, 401));
		place(*m_panelSplit, wideAt(139, 424));	// centred (193) under "Find" and Master Volume
		place(*m_find, wideAt(139, 531));
		place(*m_midiLed, ledAt(142, 673));
		for(size_t i = 0; i < m_octLeds.size(); ++i)
			place(*m_octLeds[i], ledAt(g_octLedX[i], g_octLedY));
		place(*m_octDown, wideAt(79, 798));		// side by side, centred (193) under "OCT SHIFT"
		place(*m_octUp, wideAt(198, 798));

		// Knobs: 1-3 and 4-6 in the first group, 7-12 in the second, 13-15 and 16-18 in the others
		for(size_t i = 0; i < m_knobs.size(); ++i)
		{
			place(m_knobs[i], knobAt(g_knobs[i]));
			place(*m_knobLeds[i], ledAt(g_knobLedX[i / 3], g_knobLedY[i % 3]));
			place(m_knobDisplays[i], skf(g_knobs[i].x - g_knobLcdW / 2, g_knobLcdBottom[i % 3] - g_knobLcdH, g_knobLcdW, g_knobLcdH));
		}

		// Right: display, modes, slots, navigator, Assign/Morph, Shift and the dial
		m_lcd.setBounds(sk(1781, 188, 477, 120));
		place(m_tip, skf(g_tipX, g_tipY, g_tipW, g_tipH));
		for(size_t i = 0; i < 4; ++i)
		{
			place(*m_modeLeds[i], ledAt(g_modeX[i], 474.5f));
			place(*m_modeButtons[i], wideAt(g_modeX[i] - 13.5f, 496));
			place(*m_slotLeds[i], ledAt(g_modeX[i], 705.5f));
			place(*m_slotButtons[i], wideAt(g_modeX[i] - 13.5f, 727));
		}
		place(m_presetsLed, ledAt(g_pageX[0], 705.5f));
		place(m_presetsPage, wideAt(g_pageX[0] - 13.5f, 727));
		place(m_settingsLed, ledAt(g_pageX[1], 705.5f));
		place(m_settingsPage, wideAt(g_pageX[1] - 13.5f, 727));
		// Up and down as far apart as the slot buttons (their pitch less the 114 of a button:
		// 5.67), the gap on the middle of left and right (281 + 61 / 2).
		constexpr float navGap = 119.67f - 114.0f, navMiddle = 281.0f + 61.0f / 2.0f;
		place(*m_nav[0], tallAt(2587, navMiddle - navGap / 2.0f - 117.0f));
		place(*m_nav[1], wideAt(2465, 281));
		place(*m_nav[2], wideAt(2655, 281));
		place(*m_nav[3], tallAt(2587, navMiddle + navGap / 2.0f));
		place(*m_assign, skf(g_assignX - 74, g_assignY - 74, 148, 148));
		place(*m_shift, wideAt(2323, 604));
		place(m_dial, skf(g_dialX - g_dialSize / 2, g_dialY - g_dialSize / 2, g_dialSize, g_dialSize));

		// The status bar below the face, with Extras, Patreon, Report issue and Settings at its right
		const int bar = FaceHeight + 3;
		m_status.setBounds(14, bar, getWidth() - 28 - 4 * 32, 30);
		m_extras.setBounds(getWidth() - 14 - 26 - 96, bar + 3, 26, 24);
		m_patreon.setBounds(getWidth() - 14 - 26 - 64, bar + 3, 26, 24);
		m_report.setBounds(getWidth() - 14 - 26 - 32, bar + 3, 26, 24);
		m_settings.setBounds(getWidth() - 14 - 26, bar + 3, 26, 24);
		m_drawerClip.setBounds(0, Height, getWidth(), g_extrasHeight);
		m_drawer.setSize(getWidth(), g_extrasHeight);
		// m_random.setBounds(140, 15, 100, 28);	// out of the extras for now
		m_displaysToggle.setBounds(140, 15, 180, 28);	// where Random was (Synth Settings has its page button)
		m_followToggle.setBounds(330, 15, 200, 28);
		// At the right: Restart (where there is one).
		const int right = getWidth() - 12 - 10;	// the tray's edge, less the margin above and below them
		m_restart.setBounds(right - 28, 15, 28, 28);
		m_about.setBounds((m_host.canRestart() ? m_restart.getX() - 10 : right) - 80, 15, 80, 28);
		m_tipsToggle.setBounds(m_followToggle.getRight() + 10, 15, 120, 28);
		{
			int x = m_tipsToggle.getRight() + 20;
			m_pfRandom.setBounds(x, 15, 76, 28);
			m_pfUndo.setBounds(x += 82, 15, 76, 28);
			x += 88;
			for(auto& b : m_pfVars)
			{
				b.setBounds(x, 15, 30, 28);
				x += 34;
			}
			// Between the panel functions' variants and About (78 px at 1200): counted from About alone
			// it ran under D, which came later.
			const int end = x - 4, w = 64;
			m_scope.setBounds((end + m_about.getX() - w) / 2, 15, w, 28);
		}
		if(m_synthView.isVisible())
			m_synthView.setBounds(settingsFrame());
		if(m_presetsView.isVisible())
			m_presetsView.setBounds(settingsFrame());
		placeDrawer();
	}

	// The window grows at once and the drawer slides into the room (or out of it, and then the
	// window shrinks): resizing the window itself frame by frame would stutter in some hosts.
	void Panel::setExtrasOpen(const bool _open, const bool _animate)
	{
		m_extrasOpen = _open;
		m_extras.setIcon(_open ? IconButton::Icon::ExtrasClose : IconButton::Icon::ExtrasOpen);
		m_extras.setTooltip(_open ? "Hide the extras" : "Extras: knob displays, synth settings and more");	// was "Extras: Random and more"
		if(_open)
		{
			m_drawerClip.setVisible(true);
			setSize(Width, Height + g_extrasHeight);	// the window follows its content
		}
		if(_animate && isShowing())
		{
			m_slideFrom = m_drawerShown;
			m_slideStart = -1.0;
			m_slide.emplace(this, [this](const double _now) { slideDrawer(_now); });
			return;
		}
		m_slide.reset();
		m_drawerShown = _open ? 1.0f : 0.0f;
		placeDrawer();
		if(!_open)
		{
			m_drawerClip.setVisible(false);
			setSize(Width, Height);
		}
	}

	void Panel::slideDrawer(const double _now)
	{
		constexpr double duration = 0.075;	// seconds for the whole way
		if(m_slideStart < 0)
			m_slideStart = _now;
		const float target = m_extrasOpen ? 1.0f : 0.0f;
		const float t = std::min(1.0f, static_cast<float>((_now - m_slideStart) / (duration * std::abs(target - m_slideFrom) + 1e-6)));
		const float e = 1.0f - std::pow(1.0f - t, 3.0f);	// eases out: quick, then settles
		m_drawerShown = m_slideFrom + (target - m_slideFrom) * e;
		placeDrawer();
		// Done: the window shrinks if it closed. Not from inside the attachment's own callback.
		if(t >= 1.0f)
			juce::MessageManager::callAsync([p = juce::Component::SafePointer<Panel>(this)]
			{
				if(p != nullptr && p->m_slide)
					p->setExtrasOpen(p->m_extrasOpen);
			});
	}

	void Panel::placeDrawer()
	{
		m_drawer.setTopLeftPosition(0, juce::roundToInt(-(1.0f - m_drawerShown) * static_cast<float>(g_extrasHeight)));
	}

	void Panel::setKnobDisplays(const bool _on)
	{
		m_displaysToggle.setToggleState(_on, juce::dontSendNotification);
		// A display takes its knob's LED's place: lit or dark, it says what the LED would. Ticked
		// in the extras, the displays and the LEDs fade into each other, as a display lights up.
		const bool animate = isShowing();
		auto& animator = juce::Desktop::getInstance().getAnimator();
		const int ms = juce::roundToInt(KnobDisplay::FadeSeconds * 1000.0);
		const auto show = [&](juce::Component& _c, const bool _show)
		{
			if(!animate)
				_c.setVisible(_show);
			else if(_show)
				animator.fadeIn(&_c, ms);
			else
				animator.fadeOut(&_c, ms);	// hidden at once, a picture of it fades
		};
		for(size_t k = 0; k < m_knobDisplays.size(); ++k)
		{
			show(m_knobDisplays[k], _on);
			if(_on && animate)	// what it says now, not what it said when it was last shown
			{
				const auto info = m_knobMap.read(static_cast<uint32_t>(k));
				m_knobDisplays[k].set(info, showsHz(info));
			}
		}
		for(auto* led : m_knobLeds)
			show(*led, !_on);
	}

	// A page button: the settings fade in over the knobs, or out to show them again.
	void Panel::showSynthSettings(const bool _show)
	{
		if(_show == m_synthView.isOpen())
			return;
		if(!_show)
		{
			m_synthView.close();	// its onClose puts its LED out
			return;
		}
		// From the Presets page: this one fades in over it, and it goes once covered.
		if(m_presetsView.isOpen())
			m_presetsView.close(true);
		m_synthView.open(settingsFrame());
		m_settingsLed.setOn(true);
	}

	// The active slot, where the Presets page loads, as the OS keeps it (the one the knobs follow).
	// Not its LED: the active slot's LED blinks, and while it is dark no slot would be lit.
	int Panel::activeSlot()
	{
		return m_mc.read8(g1::KnobMap::ActiveSlot + m_knobMap.osShift()) & 3;
	}

	// The same for the Presets page; one page at a time.
	void Panel::showPresets(const bool _show)
	{
		if(_show == m_presetsView.isOpen())
			return;
		if(!_show)
		{
			m_presetsView.close();
			return;
		}
		if(m_synthView.isOpen())
			m_synthView.close(true);
		m_presetsView.open(settingsFrame());
		m_presetsLed.setOn(true);
	}

	// The synth's control under the mouse, on the tooltips' display: at once, and also while it is
	// held, so a knob being turned shows its value. Blank anywhere else.
	void Panel::updateTip()
	{
		juce::String tip;
		const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
		for(auto* c = mouse.isTouch() ? nullptr : mouse.getComponentUnderMouse(); c != nullptr && isParentOf(c); c = c->getParentComponent())
		{
			if(const auto* t = c->getProperties().getVarPointer("lcdTip"))
			{
				tip = t->toString();
				break;
			}
		}
		m_tip.set(tip);
	}

	namespace
	{
		// Whether a knob moves the same parameter of the same module in both.
		bool sameAssignment(const g1::KnobInfo& _a, const g1::KnobInfo& _b)
		{
			return _a.assigned == _b.assigned && _a.slot == _b.slot && _a.section == _b.section
				&& _a.module == _b.module && _a.param == _b.param && _a.type == _b.type;
		}
	}

	// The OS ignores the knobs while Shift is down: when the window turns them (_turn: Random, its
	// reset) with Shift held, the G1 sees Shift let go first, the knobs move once it has, and Shift
	// is down again after. Without Shift they move at once. On the panel Shift stays as it was.
	void Panel::shiftAsideForKnobs(std::function<void()> _turn)
	{
		if(!m_shift->isPressed())
			return _turn();
		m_shift->pressAgain(g_knobsAfterShiftMs + g_shiftAfterRandomMs);
		juce::Timer::callAfterDelay(static_cast<int>(g_knobsAfterShiftMs), [panel = juce::Component::SafePointer<Panel>(this), turn = std::move(_turn)]
		{
			if(panel != nullptr)
				turn();
		});
	}

	void Panel::randomizeKnobs()
	{
		// Keep the patch's values the first time, and again once the assignments have changed.
		std::array<g1::KnobInfo, 18> now;
		bool same = m_haveSnapshot;
		for(uint32_t k = 0; k < 18; ++k)
		{
			now[k] = m_knobMap.read(k);
			same = same && sameAssignment(now[k], m_snapshot[k]);
		}
		if(!same)
		{
			m_snapshot = now;
			m_haveSnapshot = true;
		}
		const auto excluded = m_host.randomExcluded();
		shiftAsideForKnobs([this, excluded]
		{
			for(size_t k = 0; k < m_knobs.size(); ++k)
				if(!(excluded & (1u << k)))
					setKnobTurning(k, 1 + m_rng.nextInt(254));	// 0 and 255 the OS ignores
		});
	}

	// The G1 has the knob at _position at once, as if turned there by hand; its picture turns there
	// like any knob the G1 moves (turnKnobs), instead of jumping.
	void Panel::setKnobTurning(const size_t _knob, const int _position)
	{
		m_mc.setAdc(g_knobAdc[_knob], static_cast<uint8_t>(_position));
		m_knobTurnedAt[_knob] = juce::Time::getMillisecondCounter();
		m_knobTarget[_knob] = _position;
		startKnobTurn();
	}

	void Panel::startKnobTurn()
	{
		if(m_knobTurn)
			return;
		m_knobTurnLast = -1.0;
		m_knobTurn.emplace(this, [this](const double _now) { turnKnobs(_now); });
	}

	void Panel::KnobMenuListener::mouseDown(const juce::MouseEvent& _e)
	{
		if(!_e.mods.isPopupMenu())
			return panel.cancelLearn();	// a knob, the volume or the dial taken by hand
		for(size_t k = 0; k < panel.m_knobs.size(); ++k)
			if(_e.eventComponent == &panel.m_knobs[k])
				panel.showKnobMenu(k);
	}

	// A knob that moves something: what its patch has for MIDI controllers is read first (the knob
	// menu greys out the CCs taken), and the menu waits for it, a moment at most.
	void Panel::showKnobMenu(const size_t _knob)
	{
		const auto info = m_knobMap.read(static_cast<uint32_t>(_knob));
		if(!info.assigned)
			return showKnobMenu(_knob, info, nullptr);
		auto& link = m_host.presets();
		std::vector<g1app::PresetsLink::Control> list;
		uint64_t before = 0;
		link.controls(info.slot, list, before);
		link.readControls(info.slot);
		waitForControls(_knob, info, before, juce::Time::getMillisecondCounter());
	}

	void Panel::waitForControls(const size_t _knob, const g1::KnobInfo& _info, const uint64_t _before, const juce::uint32 _since)
	{
		std::vector<g1app::PresetsLink::Control> list;
		uint64_t revision = 0;
		const bool known = m_host.presets().controls(_info.slot, list, revision) && revision > _before;
		if(known || juce::Time::getMillisecondCounter() - _since > g_controlsWaitMs)
			return showKnobMenu(_knob, _info, known ? &list : nullptr);
		juce::Timer::callAfterDelay(20, [panel = juce::Component::SafePointer<Panel>(this), _knob, _info, _before, _since]
		{
			if(panel != nullptr)
				panel->waitForControls(_knob, _info, _before, _since);
		});
	}

	// Some knobs are better left where they are when the rest go random: an output level, say.
	// Which ones is the host's to keep (a project keeps its own in the plugin). And what the knob
	// moves can be given a MIDI controller, as an editor would (_controls: what its patch has,
	// null when it could not be read).
	void Panel::showKnobMenu(const size_t _knob, const g1::KnobInfo& _info, const std::vector<g1app::PresetsLink::Control>* _controls)
	{
		const auto excluded = m_host.randomExcluded();
		const auto bit = 1u << _knob;
		juce::PopupMenu menu;
		menu.addSectionHeader("Knob " + juce::String(static_cast<int>(_knob + 1)));
		// The item says what a click will do to this knob; the reset is there only when it has
		// something to undo.
		menu.addItem((excluded & bit) != 0 ? "Include in Random" : "Exclude from Random", [this, bit]
		{
			m_host.setRandomExcluded(m_host.randomExcluded() ^ bit);
			updateRandomExcluded();
		});
		if(excluded != 0)
			menu.addItem("Include all knobs in Random", [this]
			{
				m_host.setRandomExcluded(0);
				updateRandomExcluded();
			});
		if(_info.assigned)
			addControlMenu(menu, _knob, _info, _controls);
		showMenu(menu);
	}

	namespace
	{
		using Control = g1app::PresetsLink::Control;
		using Controls = std::vector<Control>;

		// A CC a patch may have: 0-119 but Bank Change and Sustain (the manual, "MIDI controllers").
		bool assignable(const int _cc)
		{
			return _cc >= 0 && _cc <= g_lastControl && _cc != g_bankChangeCc && _cc != g_sustainCc;
		}

		bool isOf(const Control& _c, const g1::KnobInfo& _param)
		{
			return _c.section == _param.section && _c.module == _param.module && _c.param == _param.param;
		}

		// _param's CC in _controls, or -1.
		int controlOf(const Controls& _controls, const g1::KnobInfo& _param)
		{
			const auto it = std::find_if(_controls.begin(), _controls.end(), [&](const Control& _c) { return isOf(_c, _param); });
			return it == _controls.end() ? -1 : it->ctrl;
		}

		// The parameter other than _param that has _cc, or null.
		const Control* otherWith(const Controls& _controls, const g1::KnobInfo& _param, const int _cc)
		{
			const auto it = std::find_if(_controls.begin(), _controls.end(), [&](const Control& _c) { return _c.ctrl == _cc && !isOf(_c, _param); });
			return it == _controls.end() ? nullptr : &*it;
		}

		// A parameter by its names, as a knob shows them.
		juce::String nameOf(const g1::KnobInfo& _param)
		{
			return _param.assigned ? juce::String(_param.moduleName) + " " + juce::String(_param.paramName) : juce::String("another parameter");
		}

		juce::String nameOf(g1::KnobMap& _map, const uint8_t _slot, const Control& _c)
		{
			return nameOf(_map.parameter(_slot, static_cast<uint8_t>(_c.section), static_cast<uint8_t>(_c.module), static_cast<uint8_t>(_c.param)));
		}

		// A CC another parameter of the patch has: greyed out as a menu item would be, and saying
		// which parameter, as a tooltip and on the display below the knobs (a plain menu item has no
		// tooltip). Clicked, it closes the menu and runs _takeOver.
		class TakenControlItem : public juce::PopupMenu::CustomComponent, public juce::SettableTooltipClient
		{
		public:
			TakenControlItem(const juce::String& _text, const juce::String& _usedBy, std::function<void()> _takeOver)
				: juce::PopupMenu::CustomComponent(false), m_takeOver(std::move(_takeOver))
			{
				m_item.text = _text;
				m_item.isEnabled = false;
				setTooltip(_text + " is used by " + _usedBy + "\nClick to reassign");
				setLcdTip(*this, _text + "\t" + _usedBy);
			}
			void getIdealSize(int& _w, int& _h) override
			{
				getLookAndFeel().getIdealPopupMenuItemSizeWithOptions(m_item.text, false, -1, _w, _h, juce::PopupMenu::Options());
			}
			void paint(juce::Graphics& _g) override
			{
				getLookAndFeel().drawPopupMenuItemWithOptions(_g, getLocalBounds(), false, m_item, juce::PopupMenu::Options());
			}
			void mouseUp(const juce::MouseEvent&) override
			{
				juce::PopupMenu::dismissAllActiveMenus();
				juce::MessageManager::callAsync(m_takeOver);
			}
		private:
			juce::PopupMenu::Item m_item;
			std::function<void()> m_takeOver;
		};
	}

	// The MIDI controller of what the knob moves, in the active slot's patch: MIDI Learn first, a
	// separator, None, then the CCs a patch may use (assignable) in three groups, in three columns
	// each. Its own is ticked; one another parameter has is greyed out and says which
	// (TakenControlItem). A choice is the editor's assignment.
	void Panel::addControlMenu(juce::PopupMenu& _menu, const size_t _knob, const g1::KnobInfo& _info, const std::vector<g1app::PresetsLink::Control>* _controls)
	{
		const int current = _controls ? controlOf(*_controls, _info) : -1;
		const auto assign = [this, info = _info, current](const int _cc)
		{
			if(_cc != current)
				m_host.presets().assignControl(info.slot, info.section, info.module, info.param, _cc, current);
		};

		_menu.addSectionHeader("Assign MIDI CC to " + nameOf(_info));
		if(!_controls)
			_menu.addItem("(This patch's CCs could not be read)", false, false, nullptr);
		// MIDI Learn: the next CC that comes in. The same item ends it while it waits for this knob.
		if(m_learn.knob == static_cast<int>(_knob))
			_menu.addItem("Cancel MIDI Learn", [this] { cancelLearn(); });
		else
			_menu.addItem("MIDI Learn", [this, _knob, info = _info] { startLearn(_knob, info); });
		_menu.addSeparator();
		_menu.addItem("None", true, _controls && current < 0, [assign] { assign(-1); });
		for(int first = 0; first <= g_lastControl; first += g_controlsPerGroup)
		{
			const int last = std::min(first + g_controlsPerGroup - 1, g_lastControl);
			juce::PopupMenu group;
			int count = 0;
			for(int cc = first; cc <= last; ++cc)
				count += assignable(cc) ? 1 : 0;
			const int perColumn = (count + g_controlColumns - 1) / g_controlColumns;	// in even columns, so it stays short
			for(int cc = first, row = 0; cc <= last; ++cc)
			{
				if(!assignable(cc))
					continue;
				if(row++ == perColumn)
				{
					group.addColumnBreak();
					row = 1;
				}
				if(const auto* other = _controls ? otherWith(*_controls, _info, cc) : nullptr)
				{
					// Clicked: asked as MIDI Learn asks, then the CC leaves the other parameter for this one.
					const auto takeOver = [this, info = _info, cc, other = *other, current]
					{
						askToReassign(info, cc, other, [this, info, cc, other, current]
						{
							m_host.presets().assignControl(info.slot, other.section, other.module, other.param, -1, cc);
							m_host.presets().assignControl(info.slot, info.section, info.module, info.param, cc, current);
							m_tip.flash("CC " + juce::String(cc) + " to " + nameOf(info));
						});
					};
					group.addCustomItem(g_takenItemId, std::make_unique<TakenControlItem>("CC " + juce::String(cc), nameOf(m_knobMap, _info.slot, *other), takeOver), nullptr, "CC " + juce::String(cc));
				}
				else
					group.addItem("CC " + juce::String(cc), true, cc == current, [assign, cc] { assign(cc); });
			}
			_menu.addSubMenu("CC " + juce::String(first) + "-" + juce::String(last), group, true, nullptr, current >= first && current <= last);
		}
	}

	// The knob's parameter takes the next CC that comes in (on any channel: the patch's CCs are
	// read on its slot's), the way its menu would give it. Starting it on one knob ends it on another.
	void Panel::startLearn(const size_t _knob, const g1::KnobInfo& _info)
	{
		cancelLearn();
		int channel = 0, cc = 0;
		m_learn.knob = static_cast<int>(_knob);
		m_learn.info = _info;
		m_host.lastController(channel, cc, m_learn.serial);
		m_tip.flash("MIDI Learn");
	}

	// What the learning parameter's patch has for CCs, as last read (none, if never: the reading
	// after each assignment keeps it current).
	std::vector<g1app::PresetsLink::Control> Panel::learnControls() const
	{
		Controls list;
		uint64_t revision = 0;
		m_host.presets().controls(m_learn.info.slot, list, revision);
		return list;
	}

	void Panel::cancelLearn()
	{
		if(m_learn.knob < 0)
			return;
		m_knobDisplays[static_cast<size_t>(m_learn.knob)].setPulse(-1.0f);
		const bool asking = m_learn.asking;
		m_learn = {};
		if(asking)
			m_confirm.close();	// its question goes with it
	}

	// _cc goes to the learning parameter (in place of its own), and learning ends.
	void Panel::learned(const int _cc)
	{
		const auto& info = m_learn.info;
		if(const int current = controlOf(learnControls(), info); _cc != current)
			m_host.presets().assignControl(info.slot, info.section, info.module, info.param, _cc, current);
		m_tip.flash("CC " + juce::String(_cc) + " to " + nameOf(info));
		cancelLearn();
	}

	// A CC another parameter of the patch has: taken from it for _param only if the user says so
	// (_yes). Asked by MIDI Learn and by a click on a taken CC in the knob's menu.
	void Panel::askToReassign(const g1::KnobInfo& _param, const int _cc, const g1app::PresetsLink::Control& _other, std::function<void()> _yes)
	{
		const auto other = nameOf(m_knobMap, _param.slot, _other);
		const auto self = nameOf(_param);
		m_confirm.open(*this, FaceHeight, sk(0, g_sectionsTop, 3000, 1238 - g_sectionsTop), "Reassign CC " + juce::String(_cc) + "?",
			"CC " + juce::String(_cc) + " is assigned to " + other + ".\n\nAssign it to " + self + " instead? " + other + " will have no CC.",
			"Reassign", std::move(_yes));
	}

	// While learning: taken only if the user says so. Otherwise it goes on learning.
	void Panel::askToReassign(const int _cc, const g1app::PresetsLink::Control& _other)
	{
		m_learn.asking = true;	// until the question closes (m_confirm.onClose)
		askToReassign(m_learn.info, _cc, _other, [this, knob = m_learn.knob, _cc, _other]
		{
			if(m_learn.knob != knob)
				return;
			m_host.presets().assignControl(m_learn.info.slot, _other.section, _other.module, _other.param, -1, _cc);
			learned(_cc);
		});
	}

	// Each tick while learning: a CC come in since it started goes to the parameter, unless a patch
	// cannot use it (said on the display) or another parameter has it (askToReassign). It ends
	// when the knob no longer moves that parameter. Meanwhile the knob's display pulses, or its LED
	// when the displays are off (after the LEDs are set from the G1, for this one to win).
	void Panel::updateLearn()
	{
		if(m_learn.knob < 0)
			return;
		const auto k = static_cast<size_t>(m_learn.knob);
		if(!sameAssignment(m_learn.info, m_knobMap.read(static_cast<uint32_t>(k))))
			return cancelLearn();

		int channel = 0, cc = 0;
		uint32_t serial = 0;
		// While it asks whether to take a CC from another parameter, what comes in is passed over.
		if(m_host.lastController(channel, cc, serial) && std::exchange(m_learn.serial, serial) != serial && !m_learn.asking)
		{
			const auto controls = learnControls();
			if(!assignable(cc))
				m_tip.flash("CC " + juce::String(cc) + " cannot be assigned");
			else if(const auto* other = otherWith(controls, m_learn.info, cc))
				askToReassign(cc, *other);
			else
				return learned(cc);
		}

		const double t = juce::Time::getMillisecondCounterHiRes() / 1000.0;
		const auto level = [t](const double _hz) { return 0.5f + 0.5f * static_cast<float>(std::cos(t * juce::MathConstants<double>::twoPi * _hz)); };
		const bool displays = m_host.knobDisplays();
		m_knobDisplays[k].setPulse(displays ? level(g_learnDisplayHz) : -1.0f);
		if(!displays)
			m_knobLeds[k]->setOn(level(g_learnLedHz) > 0.5f);
	}

	// The menu of the panel itself, for a right click on whatever has no menu of its own.
	void Panel::showPanelMenu()
	{
		auto* view = findParentComponentOfClass<PanelView>();
		if(view == nullptr)
			return;
		juce::PopupMenu sizes;
		const float now = view->scale();
		for(const int percent : {75, 100, 125, 150, 175, 200, 250})
		{
			const float s = static_cast<float>(percent) / 100.0f;
			sizes.addItem(juce::String(percent) + "%", true, std::abs(now - s) < 0.005f, [this, s]
			{
				if(auto* v = findParentComponentOfClass<PanelView>())
					v->setScale(s);
			});
		}
		juce::PopupMenu menu;
		menu.addSubMenu("GUI Scale", sizes);
		menu.addSeparator();
		// The emulator's settings (the gear: audio, MIDI...) and About (the extras drawer's): the
		// same as pressing them.
		menu.addItem("Emulator Settings", [this] { m_settings.onClick(); });
		menu.addItem("About", [this] { m_about.onClick(); });
		if(m_host.canScope())
			menu.addItem("Scope", [this] { m_host.openScope(); });
		showMenu(menu);
	}

	// OCT SHIFT, its keys and its LEDs: where a right click turns Octave Shift on or off.
	juce::Rectangle<int> Panel::octaveArea() const
	{
		auto area = sk(g_octaveShiftX, g_octaveShiftY, 235, 99).getUnion(m_octDown->getBounds()).getUnion(m_octUp->getBounds());
		for(const auto* led : m_octLeds)
			area = area.getUnion(led->getBounds());
		return area;
	}

	// The same switch as Octave Shift on the Synth Settings page.
	void Panel::showOctaveMenu()
	{
		const bool on = m_host.octaveShift();
		const auto set = [this](const bool _on)
		{
			m_host.setOctaveShift(_on);
			showOctaveShift();
			m_synthView.octaveShiftChanged();
		};
		juce::PopupMenu menu;
		menu.addSectionHeader("Octave Shift");
		menu.addItem("Enable (Key Mode)", true, on, [set] { set(true); });
		menu.addItem("Disable (Rack Mode)", true, !on, [set] { set(false); });
		showMenu(menu);
	}

	// What takes a right click for its own: a knob (its menu), a key that latches, and the
	// controls JUCE gives a right click to (a button clicks, a box or a slider opens or drags).
	bool Panel::hasOwnRightClick(const juce::Component* _c) const
	{
		for(; _c != nullptr && _c != this; _c = _c->getParentComponent())
		{
			if(auto* b = dynamic_cast<const PanelButton*>(_c))
				return b->isLatchable();
			if(dynamic_cast<const juce::Button*>(_c) || dynamic_cast<const juce::Slider*>(_c)
				|| dynamic_cast<const juce::ComboBox*>(_c) || dynamic_cast<const juce::TextEditor*>(_c))
				return true;
		}
		return false;
	}

	void Panel::showMenu(juce::PopupMenu& _menu)
	{
		m_tooltips.hideTip();
		m_menuLook.capture();
		_menu.setLookAndFeel(&m_menuLook);
		// Right of the pointer, its first item level with it (below a heading, if it has one).
		// JUCE lays it under a target area's bottom, or over its top when there is no room below.
		juce::PopupMenu::MenuItemIterator first(_menu);
		const bool heading = first.next() && first.getItem().isSectionHeader;
		const auto mouse = getMouseXYRelative();
		const int top = mouse.y - (heading ? g_menuHeaderH : 0) - g_menuItemH / 2;
		const auto target = localAreaToGlobal(juce::Rectangle<int>(mouse.x + 2, top - 1, 1, 1));
		_menu.showMenuAsync(juce::PopupMenu::Options().withParentComponent(this).withTargetScreenArea(target));
	}

	void Panel::updateRandomExcluded()
	{
		const auto excluded = m_host.randomExcluded();
		for(size_t k = 0; k < m_knobs.size(); ++k)
		{
			const bool out = (excluded & (1u << k)) != 0;
			m_knobs[k].getProperties().set("randomExcluded", out);
			m_knobs[k].setTooltip(out ? "Excluded from Random (right click to include it)" : "Right click: exclude from Random");
			m_knobs[k].repaint();
		}
	}

	// Only where the knob still moves the same parameter (or morph group).
	void Panel::restoreKnobs()
	{
		if(!m_haveSnapshot)
			return;
		shiftAsideForKnobs([this]
		{
			for(uint32_t k = 0; k < 18; ++k)
			{
				const auto& s = m_snapshot[k];
				if(s.assigned && sameAssignment(s, m_knobMap.read(k)))
					setKnobTurning(k, g1::KnobMap::positionFor(s.value, s.max));
			}
		});
	}

	void Panel::reportIssue() { g1gui::reportIssue(m_host); }

	juce::String statusText(const g1app::HostStats& _s, const double _peakHold)
	{
		juce::String dsp;
		for(uint32_t d = 0; d < _s.dspCount; ++d)
			dsp << (_s.dspFailed[d] ? "x" : _s.dspOn[d] ? "o" : "-");
		// String::formatted uses wide printf on Windows: never pass UTF-8 pointers to %s.
		juce::String status = juce::String::formatted("speed %5.1f%%   load %3.0f%%", _s.speed, _s.load);
#ifdef __linux__
		status += juce::String::formatted("   CPU %.1f cores", _s.cpuCores);
#endif
		status += "   DSP " + dsp + "   output 1/2 ";
		status += _peakHold > 1e-6 ? juce::String::formatted("%+.0f dB", 20.0 * std::log10(_peakHold)) : "silence";
		// The byte counters, not just the port names: when an editor says "no response from
		// synth", the first thing anybody needs to know is whether its bytes ever arrived.
		// PC in stuck at 0 means they did not; in moving and out stuck means we do not answer.
		return status + "   dropouts " + juce::String(static_cast<juce::int64>(_s.xruns)) + "   |  " + juce::String(_s.audio)
			+ juce::String::formatted("  |  PC Port in/out %llu/%llu   MIDI in/out %llu/%llu",
				static_cast<unsigned long long>(_s.pcIn), static_cast<unsigned long long>(_s.pcOut),
				static_cast<unsigned long long>(_s.midiIn), static_cast<unsigned long long>(_s.midiOut))
			+ (_s.rawMidi.empty() ? juce::String() : "  |  raw: " + juce::String(_s.rawMidi));
	}

	void reportIssue(PanelHost& _host)
	{
		const auto s = _host.stats();
		juce::String body;
		body << "**What happens**\n\n\n**How to reproduce it**\n\n\n"
			 << "**The patch**, if one is involved: attach its .pch, the very file you loaded (zip it if "
				"GitHub refuses it), and say where it comes from. Have you looked at it in an editor "
				"(outputs, inputs, mute, clock)? Does it sound when sent from Animatek NME?\n\n\n"
			 << "---\n"
			 << "- G1-Emu: " << G1_BUILD_VERSION << "\n"
			 << "- System: " << juce::SystemStats::getOperatingSystemName() << ", "
			 << juce::SystemStats::getCpuModel() << " (" << juce::SystemStats::getNumCpus() << " threads)\n"
			 << "- Audio: " << juce::String(s.audio) << "\n"
			 << "- MIDI: " << juce::String(s.midi) << (s.rawMidi.empty() ? juce::String() : ", raw: " + juce::String(s.rawMidi)) << "\n"
			 << "- " << juce::String::formatted("speed %.1f%%, load %.0f%%", s.speed, s.load)
			 << ", dropouts " << juce::String(static_cast<juce::int64>(s.xruns)) << "\n"
			 << (s.dspProblem.empty() ? juce::String() : "- " + juce::String(s.dspProblem) + "\n")
			 << "\nPlease attach **g1-emu.log**, just opened below: a few hundred KB at most of what "
				"the emulator saw (startup, dropouts, DSP failures), timestamped, which is worth more "
				"than this snapshot alone.\n";
		// The log, open and selected, so it is right there to drag into the issue: the body above
		// only says to attach it, GitHub's new-issue URL has no way to do that by itself.
		const juce::File log(g1app::logPath());
		if(log.existsAsFile())
			log.revealToUser();
		juce::URL("https://github.com/animatek/G1-Emu/issues/new?body=" + juce::URL::addEscapeChars(body, true)).launchInDefaultBrowser();
	}

	namespace
	{
		constexpr std::array<int, 4> g_slotKeys = {'A', 'B', 'C', 'D'};
		// The computer's arrows are the navigator's keys, in m_nav's order: up, left, right, down.
		const std::array<int, 4> g_navKeys = {juce::KeyPress::upKey, juce::KeyPress::leftKey, juce::KeyPress::rightKey, juce::KeyPress::downKey};
	}

	bool Panel::keyPressed(const juce::KeyPress& _key)
	{
		if(_key == juce::KeyPress::escapeKey && m_learn.knob >= 0)
		{
			cancelLearn();
			return true;
		}
		// The panel functions: R a random, Z its undo, 1-4 a variation recalled, Ctrl + 1-4 stored.
		if(m_panelFunctions && !_key.getModifiers().isShiftDown() && !_key.getModifiers().isAltDown())
		{
			const int k = juce::CharacterFunctions::toUpperCase(static_cast<juce::juce_wchar>(_key.getKeyCode()));
			const bool command = _key.getModifiers().isCommandDown();
			if(!command && (k == 'R' || k == 'Z'))
			{
				panelFunction(k == 'R' ? 0 : 3, -1);
				return true;
			}
			if(k >= '1' && k <= '4')
			{
				panelFunction(command ? 1 : 2, k - '1');
				return true;
			}
		}
		// A-D are the slot buttons and the arrows the navigator, with or without Shift: taken here
		// so the host does not act on them.
		if(std::find(g_navKeys.begin(), g_navKeys.end(), _key.getKeyCode()) != g_navKeys.end())
			return true;
		const int code = juce::CharacterFunctions::toUpperCase(static_cast<juce::juce_wchar>(_key.getKeyCode()));
		return std::find(g_slotKeys.begin(), g_slotKeys.end(), code) != g_slotKeys.end();
	}

	bool Panel::keyStateChanged(bool)
	{
		updateHeldKeys();
		return false;
	}

	void Panel::mouseDown(const juce::MouseEvent& _e)
	{
		if(!hasKeyboardFocus(true))
			grabKeyboardFocus();
		// A click on the display, a knob's display or a knob's LED ends MIDI Learn (and does only
		// that: a display does not switch to Hz with it).
		m_clickEndedLearn = false;
		if(!_e.mods.isPopupMenu() && m_learn.knob >= 0)
		{
			const auto at = _e.getEventRelativeTo(this).getPosition();
			const bool display = std::any_of(m_knobDisplays.begin(), m_knobDisplays.end(), [&](const KnobDisplay& _d) { return _e.eventComponent == &_d; });
			const bool led = std::any_of(m_knobLeds.begin(), m_knobLeds.end(), [&](const LedView* _l) { return _l->isVisible() && _l->getBounds().contains(at); });
			if(display || led || _e.eventComponent == &m_lcd)
			{
				m_clickEndedLearn = display;
				cancelLearn();
			}
		}
		if(_e.mods.isPopupMenu() && !hasOwnRightClick(_e.eventComponent) && _e.eventTime != m_menuClickAt)
		{
			m_menuClickAt = _e.eventTime;
			if(octaveArea().contains(_e.getEventRelativeTo(this).getPosition()))
				showOctaveMenu();
			else
				showPanelMenu();
		}
	}

	// Shift, A-D and the arrows on the computer's keyboard hold the panel's Shift, slot and
	// navigator buttons, as many at once as are pressed (an arrow held repeats, as with the mouse). Shift is read from the system, not from key events, so it also works
	// while the mouse is over the panel without the focus (a plugin window in a DAW); once down it
	// stays down until released wherever the mouse goes. Called on every key change and by the timer,
	// which catches what happens while the panel does not get the events.
	void Panel::updateHeldKeys()
	{
		const bool focused = hasKeyboardFocus(true);
		const bool shift = juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown();
		if(!shift)
			m_shiftSpent = false;
		m_shiftKey = shift && !m_shiftSpent && (m_shiftKey || focused || isMouseOver(true));
		m_shift->setKeyHeld(m_shiftKey);
		for(size_t i = 0; i < 4; ++i)
			m_slotButtons[i]->setKeyHeld(focused && juce::KeyPress::isKeyCurrentlyDown(g_slotKeys[i]));
		for(size_t i = 0; i < 4; ++i)
			m_nav[i]->setKeyHeld(focused && juce::KeyPress::isKeyCurrentlyDown(g_navKeys[i]));
	}

	void Panel::timerCallback()
	{
		m_lcd.repaint();
		updateHeldKeys();
		std::array<g1::KnobInfo, 18> info{};
		for(uint32_t k = 0; k < 18; ++k)
			info[k] = m_knobMap.read(k);
		updateKnobs(info);
		updateLcdTips(info);
		for(auto& [led, bit] : m_ledMap)
			led->setOn(ledLit(bit));
		// The OS does not light the octave's LEDs on the rack: the active slot's shift, -2 to +2.
		const auto octave = g1app::MidiRouting::shift(m_mc, static_cast<size_t>(activeSlot()));
		for(size_t i = 0; i < m_octLeds.size(); ++i)
			m_octLeds[i]->setOn(static_cast<int>(i) - g1app::MidiRouting::MaxShift == octave);
		showOctaveShift();	// a project's state may have changed it
		if(const bool modified = g1::osModified(m_mc); modified != m_osModified)
		{
			m_osModified = modified;
			repaint();
		}
		updateLearn();
		updateStatus();
		if(--m_panelCheckIn <= 0)
		{
			m_panelCheckIn = 60;	// every two seconds: a restart may bring another OS
			showPanelFunctions(g1::hasPanelFunctions(m_mc));
		}
	}

	void Panel::showPanelFunctions(const bool _on)
	{
		if(_on == m_panelFunctions)
			return;
		m_panelFunctions = _on;
		m_pfRandom.setVisible(_on);
		m_pfUndo.setVisible(_on);
		for(auto& b : m_pfVars)
			b.setVisible(_on);
	}

	void Panel::panelFunction(const size_t _nav, const int _slot)
	{
		if(!m_gesture.empty())
			return;		// one at a time
		updateMode();
		if(m_mode != Mode::Patch || m_shift->isPressed() || m_assign->isPressed())
		{
			m_tip.flash(m_mode != Mode::Patch ? "On the patch screen only" : m_shift->isPressed() ? "Let Shift go first" : "Let Assign go first");
			return;
		}
		static constexpr std::array<MatrixBit, 4> nav = {MatrixBit{1, 4}, MatrixBit{1, 5}, MatrixBit{1, 7}, MatrixBit{1, 6}};	// up, left, right, down
		static constexpr std::array<MatrixBit, 4> slots = {MatrixBit{0, 2}, MatrixBit{0, 3}, MatrixBit{0, 4}, MatrixBit{0, 5}};
		// Assign + the navigator key (G1-Mods moved them from Shift on 2026-11-21: Shift + A-D sets a
		// slot on or off). The random is Assign + Up here: Shift + Assign as well on the panel.
		m_gesture = {{g_btnAssign, true}, {nav[_nav], true}, {nav[_nav], false}, {g_btnAssign, false}};
		if(_slot >= 0)
		{
			m_gesture.push_back({slots[static_cast<size_t>(_slot)], true});
			m_gesture.push_back({slots[static_cast<size_t>(_slot)], false});
		}
		m_gestureAt = 0;
		stepGesture();
	}

	void Panel::stepGesture()
	{
		if(m_gestureAt >= m_gesture.size())
		{
			m_gesture.clear();
			return;
		}
		const auto [bit, down] = m_gesture[m_gestureAt++];
		m_mc.setButton(static_cast<uint32_t>(bit.row), static_cast<uint32_t>(bit.bit), down);
		juce::Timer::callAfterDelay(g_gestureStepMs, [panel = juce::Component::SafePointer<Panel>(this)]
		{
			if(panel != nullptr)
				panel->stepGesture();
		});
	}

	// With Octave Shift Off, OCT SHIFT, its keys and its LEDs are greyed out and the keys do
	// nothing; the LEDs still show the shift the patch carries, so a patch made on the keyboard
	// model shows why it plays an octave away there.
	void Panel::showOctaveShift()
	{
		const bool on = m_host.octaveShift();
		if(on == m_octaveShown && m_octDown->isEnabled() == on)
			return;
		m_octaveShown = on;
		m_octDown->setEnabled(on);
		m_octUp->setEnabled(on);
		for(auto* led : m_octLeds)
		{
			led->setEnabled(on);
			led->repaint();	// a Button repaints itself on it, a plain Component does not
		}
		repaint(sk(g_octaveShiftX, g_octaveShiftY, 235, 99));
	}

	namespace
	{
		// Whether a knob at _position sets the parameter to its value: position × (max + 1) / 256
		// (NOTES.md, "A knob's position to a value"), give or take a position, as the OS rounds a
		// little differently at times (179 gave 90 of 127, not 89). 0 and 255 change nothing.
		bool givesValue(const int _position, const g1::KnobInfo& _k)
		{
			if(_position <= 0 || _position >= 255)
				return false;
			for(const int p : {_position - 1, _position, _position + 1})
				if(p * (_k.max + 1) / 256 == _k.value)
					return true;
			return false;
		}
	}

	// The knobs follow the G1's own positions, which something else may have moved (the plugin's
	// host automation), except the one being turned by hand. Following the patch, a knob shows
	// instead where its parameter's value would put it, as a patch loaded on the hardware leaves
	// its knobs where they were; turning it starts from there. A knob on a morph group follows the
	// group's value. A knob with nothing assigned shows its position.
	void Panel::updateKnobs(const std::array<g1::KnobInfo, 18>& _info)
	{
		const auto now = juce::Time::getMillisecondCounter();
		for(size_t i = 0; i < m_knobs.size(); ++i)
		{
			if(!m_knobs[i].isMouseButtonDown())
				retargetKnob(i, _info[i], now);
		}
		if(!m_volume.isMouseButtonDown())
			m_volume.setValue(m_mc.adc(VolumeAdc), juce::dontSendNotification);
		if(m_knobDisplays[0].isVisible())
			for(uint32_t k = 0; k < 18; ++k)
				m_knobDisplays[k].set(_info[k], showsHz(_info[k]));
	}

	// Where knob _knob goes now, from _k (what it moves, and its value).
	void Panel::retargetKnob(const size_t _knob, const g1::KnobInfo& _k, const juce::uint32 _now)
	{
		const bool settling = m_knobTurnedAt[_knob] != 0 && _now - m_knobTurnedAt[_knob] < g_knobSettleMs;
		const bool fromPatch = m_followToggle.getToggleState() && _k.assigned && !settling;
		auto& target = m_knobTarget[_knob];
		const double before = target;
		// Not following the patch, a knob stays where it was turned, as on the hardware, when another
		// patch comes in. But its parameter moved by something else (a MIDI CC, an editor, #93) while
		// the knob stood still, to a value its position does not give, moves the knob there; turning
		// it, or the knob moving another parameter, brings back its own position.
		const int adc = m_mc.adc(g_knobAdc[_knob]);
		auto& showsValue = m_knobShowsValue[_knob];
		const auto& seen = m_knobSeen[_knob];
		if(!_k.assigned || !sameAssignment(_k, seen) || _k.patchGeneration != seen.patchGeneration || adc != m_knobAdcSeen[_knob])
			showsValue = false;
		else if(_k.value != seen.value && !settling && !givesValue(adc, _k))
			showsValue = true;
		m_knobSeen[_knob] = _k;
		m_knobAdcSeen[_knob] = adc;
		if(!fromPatch && !showsValue)
			target = adc;
		else if(!givesValue(static_cast<int>(target), _k))
			target = g1::KnobMap::positionFor(_k.value, _k.max);
		// else it stays: a position that already gives the value (a stepped knob turned or set by
		// Random anywhere in its value's slice) is not moved to the slice's middle.
		// Moved, it is looked at each frame for a while (turnKnobs). Moved far at once, from still, it
		// is a jump (another patch, Random) and turns into place; moved again while looked at, or a
		// little, it is being moved continuously (a controller, even thrown fast) and follows.
		if(const double moved = std::abs(target - before); moved > 0)
		{
			const bool watched = _now < m_knobFollowUntil[_knob];
			m_knobJump[_knob] = !watched && moved > g_knobFollowSteps;
			m_knobFollowUntil[_knob] = _now + g_knobFollowHoldMs;
		}
		if(target != m_knobs[_knob].getValue())
			startKnobTurn();
	}

	// Each knob still away from its target eases toward it (g_knobTurnShare), the last positions
	// one a frame. Only the picture moves: the G1's position is not written (dontSendNotification).
	// A knob taken by the mouse stops. One being moved continuously reads where it goes at each
	// frame (the panel's timer looks only 30 times a second, and it would move in steps) and eases
	// faster (g_knobFollowShare), so it neither steps nor lags.
	void Panel::turnKnobs(const double _now)
	{
		const double dt = m_knobTurnLast < 0 ? 1.0 / 60.0 : std::clamp(_now - m_knobTurnLast, 0.0, 0.1);
		m_knobTurnLast = _now;
		const double share = 1.0 - std::pow(1.0 - g_knobTurnShare, dt * 60.0);
		const double followShare = 1.0 - std::pow(1.0 - g_knobFollowShare, dt * 60.0);
		const auto now = juce::Time::getMillisecondCounter();
		bool moving = false;
		for(size_t i = 0; i < m_knobs.size(); ++i)
		{
			auto& knob = m_knobs[i];
			const bool following = now < m_knobFollowUntil[i];
			if(following && !knob.isMouseButtonDown())
			{
				retargetKnob(i, m_knobMap.read(static_cast<uint32_t>(i)), now);
				moving = true;	// still looked at, each frame, until it has been still for a while
			}
			const double from = knob.getValue(), to = m_knobTarget[i];
			if(knob.isMouseButtonDown() || from == to)
				continue;
			double step = (to - from) * (following && !m_knobJump[i] ? followShare : share);
			if(std::abs(step) < 1.0)
				step = std::clamp(to - from, -1.0, 1.0);
			knob.setValue(from + step, juce::dontSendNotification);
			moving = moving || knob.getValue() != to;
		}
		if(!moving)
			m_knobTurn.reset();
	}

	namespace
	{
		// What a knob moves, for the tooltips' display, as its display says it: with the displays
		// off, hovering a knob still tells. The value after a tab, at the right. Its number is on
		// the panel already.
		juce::String knobTip(const g1::KnobInfo& _k, const bool _hz)
		{
			if(!_k.assigned)
				return "Nothing assigned";
			const auto name = juce::String(_k.moduleName) + ", " + juce::String(_k.paramName);
			return name + "\t" + juce::String(knobValue(_k, _hz));
		}
	}

	juce::String Panel::shiftedKnobTip(const g1::KnobInfo& _k) const
	{
		if(m_mode == Mode::Edit)
			return _k.assigned ? "Clear Knob" : knobTip(_k, showsHz(_k));
		if(m_mode == Mode::Patch || m_mode == Mode::System)
			return {};
		return knobTip(_k, showsHz(_k));
	}

	std::array<uint8_t, 4> Panel::pitchKey(const g1::KnobInfo& _k)
	{
		return {_k.slot, _k.section, _k.module, _k.type};
	}

	bool Panel::showsHz(const g1::KnobInfo& _k) const
	{
		return _k.assigned && g1::hasHzReading(_k.type, _k.param) && m_hzPitches.count(pitchKey(_k)) > 0;
	}

	// What the tooltips' display says for the controls whose text changes: the knobs, the master
	// volume (in the OS's steps: it takes the knob's position halved, NOTES.md) and the buttons
	// with a second function.
	void Panel::updateLcdTips(const std::array<g1::KnobInfo, 18>& _info)
	{
		updateMode();
		const bool shift = m_shift->isPressed();
		// With Shift down, a turn changes nothing (the OS ignores it), except in Edit mode, where it
		// takes an assigned knob's assignment away (the manual, Assign/Morph).
		for(size_t i = 0; i < m_knobs.size(); ++i)
			setLcdTip(m_knobs[i], shift ? shiftedKnobTip(_info[i]) : knobTip(_info[i], showsHz(_info[i])));
		setLcdTip(m_volume, "Master Volume\t" + juce::String(m_mc.adc(VolumeAdc) / 2));
		// The active slot's octave shift, as its LEDs show it: -2 to +2.
		const int octave = g1app::MidiRouting::shift(m_mc, static_cast<size_t>(activeSlot()));
		const auto octaveText = (octave > 0 ? "+" : "") + juce::String(octave);
		// Off, the keys do nothing, as on a rack: the display says so, and where to turn it on (#92).
		const bool octaveOn = m_host.octaveShift();
		setLcdTip(*m_octDown, octaveOn ? "Oct Down\t" + octaveText : juce::String("Oct Shift Off\tRight-click"));
		setLcdTip(*m_octUp, octaveOn ? "Oct Up\t" + octaveText : juce::String("Oct Shift Off\tRight-click"));
		for(const auto& s : m_shiftNames)
			setLcdTip(*s.button, s.name(shift));
		// Where the G1 is, from its display. In Edit mode the end of the first line says which part
		// of the patch: P or C a module, T the morph groups.
		const juce::String top(m_mc.getLcd().line(0, 16));
		const juce::String bottom(m_mc.getLcd().line(1, 16));
		const juce::juce_wchar area = top.length() == 16 ? top[15] : 0;
		const bool inModule = m_mode == Mode::Edit && (area == 'P' || area == 'C');
		const bool inMorph = m_mode == Mode::Edit && area == 'T';
		// CTRL SNAP SHOT: the dial does nothing, Right sends the snapshot (the manual, Ctrl Snap Shot).
		const bool snapshot = m_mode == Mode::System && top.startsWith("CTRL SNAP SHOT");
		const bool assign = m_assign->isPressed();

		// The rotary dial: what a turn will do now (each checked with g1patchtest, NOTES.md).
		juce::String dial;
		if(bottom.startsWith("Store?"))
			dial = "Location";
		else if(bottom.startsWith("Load?"))
			dial = "Select Patch";
		else if(m_mode == Mode::Edit)
			// With Shift + Assign the G1 shows the morph's end value, or "| --" where the parameter
			// is on no morph group: then the dial has nothing to set.
			dial = inMorph ? "Morph Value" : !(shift && assign) ? "Change Value" : bottom.contains("| --") ? "" : "Morph Range";
		else if(m_mode == Mode::System)
			dial = top.startsWith("SYSTEM MENU") || snapshot ? "" : "Change Value";
		else if(bottom.startsWith("("))	// the patch display: ( 1) --  --  --
			dial = shift ? "Voices" : "Select Patch";
		setLcdTip(m_dial, dial.isEmpty() ? juce::String() : "Rotary Dial - " + dial);

		// Store: a patch in Patch mode only; Shift + Store saves the synth settings in Patch and
		// System mode; in Edit mode neither (NOTES.md, "Store").
		const juce::String storeTip = m_mode == Mode::Patch ? "Store Patch\nHold Shift: Save Synth. Settings"
			: m_mode == Mode::System ? "Hold Shift: Save Synth. Settings" : "Use in Patch or System Mode";
		if(m_modeButtons[0]->getTooltip() != storeTip)
			m_modeButtons[0]->setTooltip(storeTip);

		// The navigator: on a module's page in Edit mode Shift with it goes to another module (the
		// manual, Edit); on the morph groups Shift with it does nothing.
		const juce::String navTip = inModule ? "Hold: repeats\nHold Shift: next module" : "Hold: repeats";
		for(auto* nav : m_nav)
		{
			if(nav->getTooltip() != navTip)
				nav->setTooltip(navTip);
			if(shift && inMorph)
				setLcdTip(*nav, {});	// Shift + the navigator does nothing on the morph groups
			else if(snapshot && nav == m_nav[2])
				setLcdTip(*nav, "Nav Right - Send Snapshot");
			else
				setLcdTip(*nav, "Nav " + nav->getName() + (inModule && shift ? " - Next Module" : ""));
		}
		updateTip();
	}

	void Panel::updateStatus()
	{
		const auto s = m_host.stats();
		// MIDI LED: lights briefly with whatever comes in on the MIDI port (notes, CC)
		if(s.midiIn != m_lastMidiIn)
		{
			m_lastMidiIn = s.midiIn;
			m_midiHold = 3;
		}
		m_midiLed->setOn(m_midiHold > 0);
		if(m_midiHold > 0)
			--m_midiHold;

		m_peakHold = std::max(static_cast<double>(s.peak), m_peakHold * 0.9);
		juce::String status = statusText(s, m_peakHold);

		// Issue #64: the DAW's own meter watches its audio callback, which the emulator does not
		// run in; it can read near-idle while the G1 is actually dropping audio. Visible here
		// instead, since a number among many others in white is too easy to miss: red for a
		// dropout since the last look, amber for running close to it with none yet.
		if(s.xruns != m_lastXruns)
		{
			m_lastXruns = s.xruns;
			m_overloadHold = 30;		// ~1 s at the panel's 30 Hz, so a single dropout is seen
		}
		const bool overload = m_overloadHold > 0;
		if(overload)
			--m_overloadHold;
		m_status.setColour(juce::Label::textColourId, overload ? juce::Colours::red
			: s.load >= 90.0 ? juce::Colour(0xffffaa00) : juce::Colours::white);
		if(overload)
			status = "OVERLOAD   " + status;

		m_status.setText(status
			+ (s.dspProblem.empty() ? juce::String() : "  |  " + juce::String(s.dspProblem)), juce::dontSendNotification);
	}

	// ________________________________________________________________________

	PanelView::PanelView(PanelHost& _host) : m_host(_host), m_panel(_host)
	{
		addAndMakeVisible(m_panel);
		m_panelHeight = m_panel.getHeight();
		const float s = std::clamp(m_host.panelScale(), MinScale, MaxScale);
		setSize(juce::roundToInt(static_cast<float>(m_panel.getWidth()) * s), juce::roundToInt(static_cast<float>(m_panel.getHeight()) * s));
	}

	void PanelView::applyLimits(juce::ComponentBoundsConstrainer& _c, const double _aspect)
	{
		const auto w = [](const float _s) { return juce::roundToInt(static_cast<float>(Panel::Width) * _s); };
		_c.setFixedAspectRatio(_aspect);
		_c.setSizeLimits(w(MinScale), juce::roundToInt(w(MinScale) / _aspect), w(MaxScale), juce::roundToInt(w(MaxScale) / _aspect));
	}

	// The panel as large as it fits, centred: a window whose resizer counts its title bar, or a
	// host that ignores the proportions, leaves a margin rather than cutting the panel.
	void PanelView::resized()
	{
		const float s = std::min(scale(), static_cast<float>(getHeight()) / static_cast<float>(m_panel.getHeight()));
		if(s <= 0)
			return;
		const float x = (static_cast<float>(getWidth()) - static_cast<float>(m_panel.getWidth()) * s) * 0.5f;
		const float y = (static_cast<float>(getHeight()) - static_cast<float>(m_panel.getHeight()) * s) * 0.5f;
		m_panel.setTransform(juce::AffineTransform::scale(s).translated(x, y));
		m_host.setPanelScale(s);
	}

	void PanelView::paint(juce::Graphics& _g)
	{
		_g.fillAll(g_face);
	}

	// The panel's own size changed (not its scale): the view follows, at the scale its width says.
	// The resizer gets the new proportions first: the window it resizes would otherwise be put back
	// to the old ones, and the panel shown smaller in it, with margins.
	void PanelView::setScale(const float _scale)
	{
		const float s = std::clamp(_scale, MinScale, MaxScale);
		setSize(juce::roundToInt(static_cast<float>(m_panel.getWidth()) * s), juce::roundToInt(static_cast<float>(m_panel.getHeight()) * s));
	}

	void PanelView::childBoundsChanged(juce::Component* _child)
	{
		if(_child != &m_panel || getWidth() == 0 || m_panel.getHeight() == m_panelHeight)
			return;
		const float s = scale();
		m_panelHeight = m_panel.getHeight();
		if(onAspectChanged)
			onAspectChanged();
		setSize(getWidth(), juce::roundToInt(static_cast<float>(m_panel.getHeight()) * s));
	}
}
