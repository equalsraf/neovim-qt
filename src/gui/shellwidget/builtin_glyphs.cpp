// Glyphs drawn in code instead of from the font, so they reach the cell edges exactly
// and join neighbouring cells without seams.
//
// Ported from Ghostty (https://github.com/ghostty-org/ghostty) at c77492eff940:
// - draw/box.zig: box drawing, U+2500..U+257F
// - draw/block.zig: block elements, U+2580..U+259F
// - draw/powerline.zig: powerline symbols, U+E0B0..U+E0BF
// - draw/symbols_for_legacy_computing.zig: sextants, U+1FB00..U+1FB3B, and
//   one eighth block corners, U+1FB7C..U+1FB7F
// - draw/common.zig, canvas.zig: helpers
//
// Ghostty is used under the following license:
//
// Copyright (c) 2024 Mitchell Hashimoto, Ghostty contributors
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include "builtin_glyphs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <QPainter>
#include <QPainterPath>

namespace {

// Zig's saturating subtraction, `a -| b`
constexpr int SatSub(int a, int b) noexcept
{
	return std::max(a - b, 0);
}

// The subset of font.Metrics used here
struct Metrics
{
	int cell_width;
	int cell_height;
	int box_thickness;
};

// Ghostty's Shade, also used for canvas.zig's Color (off/on)
enum class Shade : uint8_t
{
	off = 0x00,
	light = 0x40,
	medium = 0x80,
	dark = 0xc0,
	on = 0xff,
};

// Ghostty's Canvas. PaintBuiltinGlyph() sets the painter up in device pixels with
// the origin at the cell's top left, so fills are exact and paths antialiased.
class Canvas
{
public:
	Canvas(QPainter& painter, const QColor& color) noexcept
		: m_painter{ painter }
		, m_color{ color }
	{
	}

	void rect(QRect r, Shade shade) noexcept { m_painter.fillRect(r, color(shade)); }

	void box(int x0, int y0, int x1, int y1, Shade shade) noexcept
	{
		rect({ std::min(x0, x1), std::min(y0, y1), std::abs(x1 - x0), std::abs(y1 - y0) }, shade);
	}

	void triangle(QPointF p0, QPointF p1, QPointF p2, Shade shade) noexcept
	{
		QPainterPath path{ p0 };
		path.lineTo(p1);
		path.lineTo(p2);
		path.closeSubpath();
		fillPath(path, shade);
	}

	void line(QLineF l, double thickness, Shade shade) noexcept
	{
		QPainterPath path{ l.p1() };
		path.lineTo(l.p2());
		strokePath(path, thickness, shade);
	}

	// Always with .line_cap_mode = .butt
	void strokePath(const QPainterPath& path, double line_width, Shade shade) noexcept
	{
		m_painter.setRenderHint(QPainter::Antialiasing, true);
		m_painter.strokePath(path, QPen{ color(shade), line_width, Qt::SolidLine, Qt::FlatCap });
		m_painter.setRenderHint(QPainter::Antialiasing, false);
	}

	// Ghostty insets the path by half the width; clipping and doubling the width is equivalent
	void innerStrokePath(const QPainterPath& path, double line_width, Shade shade) noexcept
	{
		m_painter.save();
		m_painter.setClipPath(path, Qt::IntersectClip);
		strokePath(path, 2 * line_width, shade);
		m_painter.restore();
	}

	void fillPath(const QPainterPath& path, Shade shade) noexcept
	{
		m_painter.setRenderHint(QPainter::Antialiasing, true);
		m_painter.fillPath(path, color(shade));
		m_painter.setRenderHint(QPainter::Antialiasing, false);
	}

private:
	[[nodiscard]] QColor color(Shade shade) const noexcept
	{
		QColor result{ m_color };
		result.setAlphaF(m_color.alphaF() * static_cast<uint8_t>(shade) / 255.0);
		return result;
	}

	QPainter& m_painter; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
	QColor m_color;
};

////////////////////////////////////////////////////////////////////////////////
// common.zig
////////////////////////////////////////////////////////////////////////////////

struct Thickness
{
	int factor;

	/// Line width in pixels for the base thickness
	[[nodiscard]] int height(int base) const noexcept { return base * factor; }

	static const Thickness light;
	static const Thickness heavy;
};
const Thickness Thickness::light{ 1 };
const Thickness Thickness::heavy{ 2 };

struct Quads
{
	bool tl = false;
	bool tr = false;
	bool bl = false;
	bool br = false;

	[[nodiscard]] constexpr Quads Tl(bool v) const noexcept { return { v, tr, bl, br }; }
	[[nodiscard]] constexpr Quads Tr(bool v) const noexcept { return { tl, v, bl, br }; }
	[[nodiscard]] constexpr Quads Bl(bool v) const noexcept { return { tl, tr, v, br }; }
	[[nodiscard]] constexpr Quads Br(bool v) const noexcept { return { tl, tr, bl, v }; }
};

enum class Corner : uint8_t
{
	tl,
	tr,
	bl,
	br,
};

struct Alignment
{
	enum : uint8_t
	{
		left,
		right,
		center
	} horizontal;
	enum : uint8_t
	{
		top,
		bottom,
		middle
	} vertical;
};
constexpr Alignment upper{ Alignment::center, Alignment::top };
constexpr Alignment lower{ Alignment::center, Alignment::bottom };
constexpr Alignment left{ Alignment::left, Alignment::middle };
constexpr Alignment right{ Alignment::right, Alignment::middle };

// common.zig#L211-L233: Fraction.min() and max(). min rounds from the far end,
// so both halves of 7px are 4px: 0..4 and 3..7.
int FractionMin(double fraction, int size) noexcept
{
	return size - static_cast<int>(std::round((1.0 - fraction) * size));
}

int FractionMax(double fraction, int size) noexcept
{
	return static_cast<int>(std::round(fraction * size));
}

void fill(
	const Metrics& metrics, Canvas& canvas, double x0, double x1, double y0, double y1) noexcept
{
	canvas.box(FractionMin(x0, metrics.cell_width),
		FractionMin(y0, metrics.cell_height),
		FractionMax(x1, metrics.cell_width),
		FractionMax(y1, metrics.cell_height),
		Shade::on);
}

void vlineMiddle(const Metrics& metrics, Canvas& canvas, Thickness thickness) noexcept
{
	const int thick_px{ thickness.height(metrics.box_thickness) };
	const int x{ SatSub(metrics.cell_width, thick_px) / 2 };
	canvas.box(x, 0, x + thick_px, metrics.cell_height, Shade::on);
}

void hlineMiddle(const Metrics& metrics, Canvas& canvas, Thickness thickness) noexcept
{
	const int thick_px{ thickness.height(metrics.box_thickness) };
	const int y{ SatSub(metrics.cell_height, thick_px) / 2 };
	canvas.box(0, y, metrics.cell_width, y + thick_px, Shade::on);
}

////////////////////////////////////////////////////////////////////////////////
// box.zig: Box Drawing | U+2500...U+257F
////////////////////////////////////////////////////////////////////////////////

enum Style : uint8_t
{
	none,
	light,
	heavy,
	double_,
};

/// Specification of a traditional intersection-style line/box-drawing char,
/// which can have a different style of line from each edge to the center.
struct Lines
{
	Style up = none;
	Style right = none;
	Style down = none;
	Style left = none;

	[[nodiscard]] constexpr Lines Up(Style s) const noexcept { return { s, right, down, left }; }
	[[nodiscard]] constexpr Lines Right(Style s) const noexcept { return { up, s, down, left }; }
	[[nodiscard]] constexpr Lines Down(Style s) const noexcept { return { up, right, s, left }; }
	[[nodiscard]] constexpr Lines Left(Style s) const noexcept { return { up, right, down, s }; }
};

// box.zig#L399-L636
void linesChar(const Metrics& metrics, Canvas& canvas, Lines lines) noexcept
{
	const int light_px{ Thickness::light.height(metrics.box_thickness) };
	const int heavy_px{ Thickness::heavy.height(metrics.box_thickness) };

	// Top and bottom of light, heavy and doubled horizontal strokes
	const int h_light_top{ SatSub(metrics.cell_height, light_px) / 2 };
	const int h_light_bottom{ h_light_top + light_px };
	const int h_heavy_top{ SatSub(metrics.cell_height, heavy_px) / 2 };
	const int h_heavy_bottom{ h_heavy_top + heavy_px };
	const int h_double_top{ SatSub(h_light_top, light_px) };
	const int h_double_bottom{ h_light_bottom + light_px };

	// Left and right of light, heavy and doubled vertical strokes
	const int v_light_left{ SatSub(metrics.cell_width, light_px) / 2 };
	const int v_light_right{ v_light_left + light_px };
	const int v_heavy_left{ SatSub(metrics.cell_width, heavy_px) / 2 };
	const int v_heavy_right{ v_heavy_left + heavy_px };
	const int v_double_left{ SatSub(v_light_left, light_px) };
	const int v_double_right{ v_light_right + light_px };

	const auto& l{ lines };

	// The bottom of the up line
	int up_bottom{ h_light_top };
	if (l.left == heavy || l.right == heavy)
		up_bottom = h_heavy_bottom;
	else if (l.left != l.right || l.down == l.up)
		up_bottom = (l.left == double_ || l.right == double_) ? h_double_bottom : h_light_bottom;
	else if (l.left == none && l.right == none)
		up_bottom = h_light_bottom;

	// The top of the down line
	int down_top{ h_light_bottom };
	if (l.left == heavy || l.right == heavy)
		down_top = h_heavy_top;
	else if (l.left != l.right || l.up == l.down)
		down_top = (l.left == double_ || l.right == double_) ? h_double_top : h_light_top;
	else if (l.left == none && l.right == none)
		down_top = h_light_top;

	// The right of the left line
	int left_right{ v_light_left };
	if (l.up == heavy || l.down == heavy)
		left_right = v_heavy_right;
	else if (l.up != l.down || l.left == l.right)
		left_right = (l.up == double_ || l.down == double_) ? v_double_right : v_light_right;
	else if (l.up == none && l.down == none)
		left_right = v_light_right;

	// The left of the right line
	int right_left{ v_light_right };
	if (l.up == heavy || l.down == heavy)
		right_left = v_heavy_left;
	else if (l.up != l.down || l.right == l.left)
		right_left = (l.up == double_ || l.down == double_) ? v_double_left : v_light_left;
	else if (l.up == none && l.down == none)
		right_left = v_light_left;

	const int w{ metrics.cell_width };
	const int h{ metrics.cell_height };
	const Shade on{ Shade::on };

	switch (l.up) {
		case none:
			break;
		case light:
			canvas.box(v_light_left, 0, v_light_right, up_bottom, on);
			break;
		case heavy:
			canvas.box(v_heavy_left, 0, v_heavy_right, up_bottom, on);
			break;
		case double_:
		{
			const int left_bottom{ (l.left == double_) ? h_light_top : up_bottom };
			const int right_bottom{ (l.right == double_) ? h_light_top : up_bottom };
			canvas.box(v_double_left, 0, v_light_left, left_bottom, on);
			canvas.box(v_light_right, 0, v_double_right, right_bottom, on);
			break;
		}
	}

	switch (l.right) {
		case none:
			break;
		case light:
			canvas.box(right_left, h_light_top, w, h_light_bottom, on);
			break;
		case heavy:
			canvas.box(right_left, h_heavy_top, w, h_heavy_bottom, on);
			break;
		case double_:
		{
			const int top_left{ (l.up == double_) ? v_light_right : right_left };
			const int bottom_left{ (l.down == double_) ? v_light_right : right_left };
			canvas.box(top_left, h_double_top, w, h_light_top, on);
			canvas.box(bottom_left, h_light_bottom, w, h_double_bottom, on);
			break;
		}
	}

	switch (l.down) {
		case none:
			break;
		case light:
			canvas.box(v_light_left, down_top, v_light_right, h, on);
			break;
		case heavy:
			canvas.box(v_heavy_left, down_top, v_heavy_right, h, on);
			break;
		case double_:
		{
			const int left_top{ (l.left == double_) ? h_light_bottom : down_top };
			const int right_top{ (l.right == double_) ? h_light_bottom : down_top };
			canvas.box(v_double_left, left_top, v_light_left, h, on);
			canvas.box(v_light_right, right_top, v_double_right, h, on);
			break;
		}
	}

	switch (l.left) {
		case none:
			break;
		case light:
			canvas.box(0, h_light_top, left_right, h_light_bottom, on);
			break;
		case heavy:
			canvas.box(0, h_heavy_top, left_right, h_heavy_bottom, on);
			break;
		case double_:
		{
			const int top_right{ (l.up == double_) ? v_light_left : left_right };
			const int bottom_right{ (l.down == double_) ? v_light_left : left_right };
			canvas.box(0, h_double_top, top_right, h_light_top, on);
			canvas.box(0, h_light_bottom, bottom_right, h_double_bottom, on);
			break;
		}
	}
}

// box.zig#L638-L692
void lightDiagonal(const Metrics& metrics, Canvas& canvas, bool upperRightToLowerLeft) noexcept
{
	const double float_width{ static_cast<double>(metrics.cell_width) };
	const double float_height{ static_cast<double>(metrics.cell_height) };

	// We overshoot the corners by a tiny bit, but we need to
	// maintain the correct slope, so we calculate that here.
	const double slope_x{ std::min(1.0, float_width / float_height) };
	const double slope_y{ std::min(1.0, float_height / float_width) };

	const QLineF l{ upperRightToLowerLeft ? QLineF{ float_width + 0.5 * slope_x,
												-0.5 * slope_y,
												-0.5 * slope_x,
												float_height + 0.5 * slope_y } :
											QLineF{ -0.5 * slope_x,
												-0.5 * slope_y,
												float_width + 0.5 * slope_x,
												float_height + 0.5 * slope_y } };
	canvas.line(l, Thickness::light.height(metrics.box_thickness), Shade::on);
}

void lightDiagonalUpperRightToLowerLeft(const Metrics& metrics, Canvas& canvas) noexcept
{
	lightDiagonal(metrics, canvas, true);
}

void lightDiagonalUpperLeftToLowerRight(const Metrics& metrics, Canvas& canvas) noexcept
{
	lightDiagonal(metrics, canvas, false);
}

void lightDiagonalCross(const Metrics& metrics, Canvas& canvas) noexcept
{
	lightDiagonalUpperRightToLowerLeft(metrics, canvas);
	lightDiagonalUpperLeftToLowerRight(metrics, canvas);
}

// box.zig#L694-L777
void arc(const Metrics& metrics, Canvas& canvas, Corner corner, Thickness thickness) noexcept
{
	const int thick_px{ thickness.height(metrics.box_thickness) };
	const double float_width{ static_cast<double>(metrics.cell_width) };
	const double float_height{ static_cast<double>(metrics.cell_height) };
	const double float_thick{ static_cast<double>(thick_px) };
	const int center_x_px{ SatSub(metrics.cell_width, thick_px) / 2 };
	const int center_y_px{ SatSub(metrics.cell_height, thick_px) / 2 };
	const double center_x{ center_x_px + float_thick / 2 };
	const double center_y{ center_y_px + float_thick / 2 };

	const double r{ std::min(float_width, float_height) / 2 };

	// Control point distance from the center, as a fraction of r
	const double s{ 0.25 };

	// Ghostty spells out all four corners, which differ only in direction
	const bool top{ corner == Corner::tl || corner == Corner::tr };
	const bool leftward{ corner == Corner::tl || corner == Corner::bl };
	const double dy{ top ? -1.0 : 1.0 };
	const double dx{ leftward ? -1.0 : 1.0 };

	QPainterPath path{ QPointF{ center_x, top ? 0 : float_height } };
	path.lineTo(center_x, center_y + dy * r);
	path.cubicTo(center_x,
		center_y + dy * s * r,
		center_x + dx * s * r,
		center_y,
		center_x + dx * r,
		center_y);
	path.lineTo(leftward ? 0 : float_width, center_y);

	canvas.strokePath(path, float_thick, Shade::on);
}

// box.zig#L779-L929: dashHorizontal() and dashVertical(). Dashes tile evenly:
// half gaps at both ends horizontally, one gap at the bottom vertically.
void dash(const Metrics& metrics,
	Canvas& canvas,
	bool vertical,
	int count,
	int thick_px,
	int desired_gap) noexcept
{
	Q_ASSERT(count >= 2 && count <= 4);

	const int length{ vertical ? metrics.cell_height : metrics.cell_width };
	const int gap_count{ count };

	// No room for a 1px dash and gap each: draw a solid line
	if (length < count + gap_count) {
		if (vertical) {
			vlineMiddle(metrics, canvas, Thickness::light);
		}
		else {
			hlineMiddle(metrics, canvas, Thickness::light);
		}
		return;
	}

	// Gaps take at most half the length
	const int gap{ std::min(desired_gap, length / (2 * count)) };
	const int total_dash{ length - gap_count * gap };
	const int dash_length{ total_dash / count };

	// Centered across the line
	const int across{ SatSub(vertical ? metrics.cell_width : metrics.cell_height, thick_px) / 2 };

	// Horizontal starts half a gap in, vertical at the top
	int pos{ vertical ? 0 : gap / 2 };

	// Leftover pixels go to the dashes, where they show less than in the gaps
	int extra{ total_dash % count };

	for (int i = 0; i < count; i++) {
		int pos1{ pos + dash_length };
		if (extra > 0) {
			extra -= 1;
			pos1 += 1;
		}
		if (vertical) {
			canvas.box(across, pos, across + thick_px, pos1, Shade::on);
		}
		else {
			canvas.box(pos, across, pos1, across + thick_px, Shade::on);
		}
		pos = pos1 + gap;
	}
}

void dashHorizontal(
	const Metrics& metrics, Canvas& canvas, int count, int thick_px, int desired_gap) noexcept
{
	dash(metrics, canvas, false, count, thick_px, desired_gap);
}

void dashVertical(
	const Metrics& metrics, Canvas& canvas, int count, int thick_px, int desired_gap) noexcept
{
	dash(metrics, canvas, true, count, thick_px, desired_gap);
}

// box.zig#L48-L397, one line per case
void draw2500_257F(char32_t cp, Canvas& canvas, const Metrics& metrics) noexcept
{
	const int light_px{ Thickness::light.height(metrics.box_thickness) };
	const int heavy_px{ Thickness::heavy.height(metrics.box_thickness) };

	// clang-format off
	switch (cp) {
		case 0x2500: linesChar(metrics, canvas, Lines{}.Left(light).Right(light)); break; // '─'
		case 0x2501: linesChar(metrics, canvas, Lines{}.Left(heavy).Right(heavy)); break; // '━'
		case 0x2502: linesChar(metrics, canvas, Lines{}.Up(light).Down(light)); break; // '│'
		case 0x2503: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(heavy)); break; // '┃'
		case 0x2504: dashHorizontal(metrics, canvas, 3, light_px, std::max(4, light_px)); break; // '┄'
		case 0x2505: dashHorizontal(metrics, canvas, 3, heavy_px, std::max(4, light_px)); break; // '┅'
		case 0x2506: dashVertical(metrics, canvas, 3, light_px, std::max(4, light_px)); break; // '┆'
		case 0x2507: dashVertical(metrics, canvas, 3, heavy_px, std::max(4, light_px)); break; // '┇'
		case 0x2508: dashHorizontal(metrics, canvas, 4, light_px, std::max(4, light_px)); break; // '┈'
		case 0x2509: dashHorizontal(metrics, canvas, 4, heavy_px, std::max(4, light_px)); break; // '┉'
		case 0x250a: dashVertical(metrics, canvas, 4, light_px, std::max(4, light_px)); break; // '┊'
		case 0x250b: dashVertical(metrics, canvas, 4, heavy_px, std::max(4, light_px)); break; // '┋'
		case 0x250c: linesChar(metrics, canvas, Lines{}.Down(light).Right(light)); break; // '┌'
		case 0x250d: linesChar(metrics, canvas, Lines{}.Down(light).Right(heavy)); break; // '┍'
		case 0x250e: linesChar(metrics, canvas, Lines{}.Down(heavy).Right(light)); break; // '┎'
		case 0x250f: linesChar(metrics, canvas, Lines{}.Down(heavy).Right(heavy)); break; // '┏'
		case 0x2510: linesChar(metrics, canvas, Lines{}.Down(light).Left(light)); break; // '┐'
		case 0x2511: linesChar(metrics, canvas, Lines{}.Down(light).Left(heavy)); break; // '┑'
		case 0x2512: linesChar(metrics, canvas, Lines{}.Down(heavy).Left(light)); break; // '┒'
		case 0x2513: linesChar(metrics, canvas, Lines{}.Down(heavy).Left(heavy)); break; // '┓'
		case 0x2514: linesChar(metrics, canvas, Lines{}.Up(light).Right(light)); break; // '└'
		case 0x2515: linesChar(metrics, canvas, Lines{}.Up(light).Right(heavy)); break; // '┕'
		case 0x2516: linesChar(metrics, canvas, Lines{}.Up(heavy).Right(light)); break; // '┖'
		case 0x2517: linesChar(metrics, canvas, Lines{}.Up(heavy).Right(heavy)); break; // '┗'
		case 0x2518: linesChar(metrics, canvas, Lines{}.Up(light).Left(light)); break; // '┘'
		case 0x2519: linesChar(metrics, canvas, Lines{}.Up(light).Left(heavy)); break; // '┙'
		case 0x251a: linesChar(metrics, canvas, Lines{}.Up(heavy).Left(light)); break; // '┚'
		case 0x251b: linesChar(metrics, canvas, Lines{}.Up(heavy).Left(heavy)); break; // '┛'
		case 0x251c: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Right(light)); break; // '├'
		case 0x251d: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Right(heavy)); break; // '┝'
		case 0x251e: linesChar(metrics, canvas, Lines{}.Up(heavy).Right(light).Down(light)); break; // '┞'
		case 0x251f: linesChar(metrics, canvas, Lines{}.Down(heavy).Right(light).Up(light)); break; // '┟'
		case 0x2520: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(heavy).Right(light)); break; // '┠'
		case 0x2521: linesChar(metrics, canvas, Lines{}.Down(light).Right(heavy).Up(heavy)); break; // '┡'
		case 0x2522: linesChar(metrics, canvas, Lines{}.Up(light).Right(heavy).Down(heavy)); break; // '┢'
		case 0x2523: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(heavy).Right(heavy)); break; // '┣'
		case 0x2524: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Left(light)); break; // '┤'
		case 0x2525: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Left(heavy)); break; // '┥'
		case 0x2526: linesChar(metrics, canvas, Lines{}.Up(heavy).Left(light).Down(light)); break; // '┦'
		case 0x2527: linesChar(metrics, canvas, Lines{}.Down(heavy).Left(light).Up(light)); break; // '┧'
		case 0x2528: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(heavy).Left(light)); break; // '┨'
		case 0x2529: linesChar(metrics, canvas, Lines{}.Down(light).Left(heavy).Up(heavy)); break; // '┩'
		case 0x252a: linesChar(metrics, canvas, Lines{}.Up(light).Left(heavy).Down(heavy)); break; // '┪'
		case 0x252b: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(heavy).Left(heavy)); break; // '┫'
		case 0x252c: linesChar(metrics, canvas, Lines{}.Down(light).Left(light).Right(light)); break; // '┬'
		case 0x252d: linesChar(metrics, canvas, Lines{}.Left(heavy).Right(light).Down(light)); break; // '┭'
		case 0x252e: linesChar(metrics, canvas, Lines{}.Right(heavy).Left(light).Down(light)); break; // '┮'
		case 0x252f: linesChar(metrics, canvas, Lines{}.Down(light).Left(heavy).Right(heavy)); break; // '┯'
		case 0x2530: linesChar(metrics, canvas, Lines{}.Down(heavy).Left(light).Right(light)); break; // '┰'
		case 0x2531: linesChar(metrics, canvas, Lines{}.Right(light).Left(heavy).Down(heavy)); break; // '┱'
		case 0x2532: linesChar(metrics, canvas, Lines{}.Left(light).Right(heavy).Down(heavy)); break; // '┲'
		case 0x2533: linesChar(metrics, canvas, Lines{}.Down(heavy).Left(heavy).Right(heavy)); break; // '┳'
		case 0x2534: linesChar(metrics, canvas, Lines{}.Up(light).Left(light).Right(light)); break; // '┴'
		case 0x2535: linesChar(metrics, canvas, Lines{}.Left(heavy).Right(light).Up(light)); break; // '┵'
		case 0x2536: linesChar(metrics, canvas, Lines{}.Right(heavy).Left(light).Up(light)); break; // '┶'
		case 0x2537: linesChar(metrics, canvas, Lines{}.Up(light).Left(heavy).Right(heavy)); break; // '┷'
		case 0x2538: linesChar(metrics, canvas, Lines{}.Up(heavy).Left(light).Right(light)); break; // '┸'
		case 0x2539: linesChar(metrics, canvas, Lines{}.Right(light).Left(heavy).Up(heavy)); break; // '┹'
		case 0x253a: linesChar(metrics, canvas, Lines{}.Left(light).Right(heavy).Up(heavy)); break; // '┺'
		case 0x253b: linesChar(metrics, canvas, Lines{}.Up(heavy).Left(heavy).Right(heavy)); break; // '┻'
		case 0x253c: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Left(light).Right(light)); break; // '┼'
		case 0x253d: linesChar(metrics, canvas, Lines{}.Left(heavy).Right(light).Up(light).Down(light)); break; // '┽'
		case 0x253e: linesChar(metrics, canvas, Lines{}.Right(heavy).Left(light).Up(light).Down(light)); break; // '┾'
		case 0x253f: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Left(heavy).Right(heavy)); break; // '┿'
		case 0x2540: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(light).Left(light).Right(light)); break; // '╀'
		case 0x2541: linesChar(metrics, canvas, Lines{}.Down(heavy).Up(light).Left(light).Right(light)); break; // '╁'
		case 0x2542: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(heavy).Left(light).Right(light)); break; // '╂'
		case 0x2543: linesChar(metrics, canvas, Lines{}.Left(heavy).Up(heavy).Right(light).Down(light)); break; // '╃'
		case 0x2544: linesChar(metrics, canvas, Lines{}.Right(heavy).Up(heavy).Left(light).Down(light)); break; // '╄'
		case 0x2545: linesChar(metrics, canvas, Lines{}.Left(heavy).Down(heavy).Right(light).Up(light)); break; // '╅'
		case 0x2546: linesChar(metrics, canvas, Lines{}.Right(heavy).Down(heavy).Left(light).Up(light)); break; // '╆'
		case 0x2547: linesChar(metrics, canvas, Lines{}.Down(light).Up(heavy).Left(heavy).Right(heavy)); break; // '╇'
		case 0x2548: linesChar(metrics, canvas, Lines{}.Up(light).Down(heavy).Left(heavy).Right(heavy)); break; // '╈'
		case 0x2549: linesChar(metrics, canvas, Lines{}.Right(light).Left(heavy).Up(heavy).Down(heavy)); break; // '╉'
		case 0x254a: linesChar(metrics, canvas, Lines{}.Left(light).Right(heavy).Up(heavy).Down(heavy)); break; // '╊'
		case 0x254b: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(heavy).Left(heavy).Right(heavy)); break; // '╋'
		case 0x254c: dashHorizontal(metrics, canvas, 2, light_px, light_px); break; // '╌'
		case 0x254d: dashHorizontal(metrics, canvas, 2, heavy_px, heavy_px); break; // '╍'
		case 0x254e: dashVertical(metrics, canvas, 2, light_px, heavy_px); break; // '╎'
		case 0x254f: dashVertical(metrics, canvas, 2, heavy_px, heavy_px); break; // '╏'
		case 0x2550: linesChar(metrics, canvas, Lines{}.Left(double_).Right(double_)); break; // '═'
		case 0x2551: linesChar(metrics, canvas, Lines{}.Up(double_).Down(double_)); break; // '║'
		case 0x2552: linesChar(metrics, canvas, Lines{}.Down(light).Right(double_)); break; // '╒'
		case 0x2553: linesChar(metrics, canvas, Lines{}.Down(double_).Right(light)); break; // '╓'
		case 0x2554: linesChar(metrics, canvas, Lines{}.Down(double_).Right(double_)); break; // '╔'
		case 0x2555: linesChar(metrics, canvas, Lines{}.Down(light).Left(double_)); break; // '╕'
		case 0x2556: linesChar(metrics, canvas, Lines{}.Down(double_).Left(light)); break; // '╖'
		case 0x2557: linesChar(metrics, canvas, Lines{}.Down(double_).Left(double_)); break; // '╗'
		case 0x2558: linesChar(metrics, canvas, Lines{}.Up(light).Right(double_)); break; // '╘'
		case 0x2559: linesChar(metrics, canvas, Lines{}.Up(double_).Right(light)); break; // '╙'
		case 0x255a: linesChar(metrics, canvas, Lines{}.Up(double_).Right(double_)); break; // '╚'
		case 0x255b: linesChar(metrics, canvas, Lines{}.Up(light).Left(double_)); break; // '╛'
		case 0x255c: linesChar(metrics, canvas, Lines{}.Up(double_).Left(light)); break; // '╜'
		case 0x255d: linesChar(metrics, canvas, Lines{}.Up(double_).Left(double_)); break; // '╝'
		case 0x255e: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Right(double_)); break; // '╞'
		case 0x255f: linesChar(metrics, canvas, Lines{}.Up(double_).Down(double_).Right(light)); break; // '╟'
		case 0x2560: linesChar(metrics, canvas, Lines{}.Up(double_).Down(double_).Right(double_)); break; // '╠'
		case 0x2561: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Left(double_)); break; // '╡'
		case 0x2562: linesChar(metrics, canvas, Lines{}.Up(double_).Down(double_).Left(light)); break; // '╢'
		case 0x2563: linesChar(metrics, canvas, Lines{}.Up(double_).Down(double_).Left(double_)); break; // '╣'
		case 0x2564: linesChar(metrics, canvas, Lines{}.Down(light).Left(double_).Right(double_)); break; // '╤'
		case 0x2565: linesChar(metrics, canvas, Lines{}.Down(double_).Left(light).Right(light)); break; // '╥'
		case 0x2566: linesChar(metrics, canvas, Lines{}.Down(double_).Left(double_).Right(double_)); break; // '╦'
		case 0x2567: linesChar(metrics, canvas, Lines{}.Up(light).Left(double_).Right(double_)); break; // '╧'
		case 0x2568: linesChar(metrics, canvas, Lines{}.Up(double_).Left(light).Right(light)); break; // '╨'
		case 0x2569: linesChar(metrics, canvas, Lines{}.Up(double_).Left(double_).Right(double_)); break; // '╩'
		case 0x256a: linesChar(metrics, canvas, Lines{}.Up(light).Down(light).Left(double_).Right(double_)); break; // '╪'
		case 0x256b: linesChar(metrics, canvas, Lines{}.Up(double_).Down(double_).Left(light).Right(light)); break; // '╫'
		case 0x256c: linesChar(metrics, canvas, Lines{}.Up(double_).Down(double_).Left(double_).Right(double_)); break; // '╬'
		case 0x256d: arc(metrics, canvas, Corner::br, Thickness::light); break; // '╭'
		case 0x256e: arc(metrics, canvas, Corner::bl, Thickness::light); break; // '╮'
		case 0x256f: arc(metrics, canvas, Corner::tl, Thickness::light); break; // '╯'
		case 0x2570: arc(metrics, canvas, Corner::tr, Thickness::light); break; // '╰'
		case 0x2571: lightDiagonalUpperRightToLowerLeft(metrics, canvas); break; // '╱'
		case 0x2572: lightDiagonalUpperLeftToLowerRight(metrics, canvas); break; // '╲'
		case 0x2573: lightDiagonalCross(metrics, canvas); break; // '╳'
		case 0x2574: linesChar(metrics, canvas, Lines{}.Left(light)); break; // '╴'
		case 0x2575: linesChar(metrics, canvas, Lines{}.Up(light)); break; // '╵'
		case 0x2576: linesChar(metrics, canvas, Lines{}.Right(light)); break; // '╶'
		case 0x2577: linesChar(metrics, canvas, Lines{}.Down(light)); break; // '╷'
		case 0x2578: linesChar(metrics, canvas, Lines{}.Left(heavy)); break; // '╸'
		case 0x2579: linesChar(metrics, canvas, Lines{}.Up(heavy)); break; // '╹'
		case 0x257a: linesChar(metrics, canvas, Lines{}.Right(heavy)); break; // '╺'
		case 0x257b: linesChar(metrics, canvas, Lines{}.Down(heavy)); break; // '╻'
		case 0x257c: linesChar(metrics, canvas, Lines{}.Left(light).Right(heavy)); break; // '╼'
		case 0x257d: linesChar(metrics, canvas, Lines{}.Up(light).Down(heavy)); break; // '╽'
		case 0x257e: linesChar(metrics, canvas, Lines{}.Left(heavy).Right(light)); break; // '╾'
		case 0x257f: linesChar(metrics, canvas, Lines{}.Up(heavy).Down(light)); break; // '╿'
		default: break;
	}
	// clang-format on
}

////////////////////////////////////////////////////////////////////////////////
// block.zig: Block Elements | U+2580...U+259F
////////////////////////////////////////////////////////////////////////////////

constexpr double one_eighth{ 0.125 };
constexpr double one_quarter{ 0.25 };
constexpr double three_eighths{ 0.375 };
constexpr double half{ 0.5 };
constexpr double five_eighths{ 0.625 };
constexpr double three_quarters{ 0.75 };
constexpr double seven_eighths{ 0.875 };

// block.zig#L111-L152: block() and blockShade()
void block(const Metrics& metrics,
	Canvas& canvas,
	Alignment alignment,
	double width,
	double height,
	Shade shade = Shade::on) noexcept
{
	const int w{ static_cast<int>(std::round(metrics.cell_width * width)) };
	const int h{ static_cast<int>(std::round(metrics.cell_height * height)) };

	int x{ (metrics.cell_width - w) / 2 };
	switch (alignment.horizontal) {
		case Alignment::left:
			x = 0;
			break;
		case Alignment::right:
			x = metrics.cell_width - w;
			break;
		case Alignment::center:
			break;
	}
	int y{ (metrics.cell_height - h) / 2 };
	switch (alignment.vertical) {
		case Alignment::top:
			y = 0;
			break;
		case Alignment::bottom:
			y = metrics.cell_height - h;
			break;
		case Alignment::middle:
			break;
	}

	canvas.rect({ x, y, w, h }, shade);
}

void fullBlockShade(const Metrics& metrics, Canvas& canvas, Shade shade) noexcept
{
	canvas.box(0, 0, metrics.cell_width, metrics.cell_height, shade);
}

void quadrant(const Metrics& metrics, Canvas& canvas, Quads quads) noexcept
{
	if (quads.tl) {
		fill(metrics, canvas, 0, half, 0, half);
	}
	if (quads.tr) {
		fill(metrics, canvas, half, 1, 0, half);
	}
	if (quads.bl) {
		fill(metrics, canvas, 0, half, half, 1);
	}
	if (quads.br) {
		fill(metrics, canvas, half, 1, half, 1);
	}
}

// block.zig#L30-L109, one line per case
void draw2580_259F(char32_t cp, Canvas& canvas, const Metrics& metrics) noexcept
{
	// clang-format off
	switch (cp) {
		case 0x2580: block(metrics, canvas, upper, 1, half); break; // '▀' UPPER HALF BLOCK
		case 0x2581: block(metrics, canvas, lower, 1, one_eighth); break; // '▁' LOWER ONE EIGHTH BLOCK
		case 0x2582: block(metrics, canvas, lower, 1, one_quarter); break; // '▂' LOWER ONE QUARTER BLOCK
		case 0x2583: block(metrics, canvas, lower, 1, three_eighths); break; // '▃' LOWER THREE EIGHTHS BLOCK
		case 0x2584: block(metrics, canvas, lower, 1, half); break; // '▄' LOWER HALF BLOCK
		case 0x2585: block(metrics, canvas, lower, 1, five_eighths); break; // '▅' LOWER FIVE EIGHTHS BLOCK
		case 0x2586: block(metrics, canvas, lower, 1, three_quarters); break; // '▆' LOWER THREE QUARTERS BLOCK
		case 0x2587: block(metrics, canvas, lower, 1, seven_eighths); break; // '▇' LOWER SEVEN EIGHTHS BLOCK
		case 0x2588: fullBlockShade(metrics, canvas, Shade::on); break; // '█' FULL BLOCK
		case 0x2589: block(metrics, canvas, left, seven_eighths, 1); break; // '▉' LEFT SEVEN EIGHTHS BLOCK
		case 0x258a: block(metrics, canvas, left, three_quarters, 1); break; // '▊' LEFT THREE QUARTERS BLOCK
		case 0x258b: block(metrics, canvas, left, five_eighths, 1); break; // '▋' LEFT FIVE EIGHTHS BLOCK
		case 0x258c: block(metrics, canvas, left, half, 1); break; // '▌' LEFT HALF BLOCK
		case 0x258d: block(metrics, canvas, left, three_eighths, 1); break; // '▍' LEFT THREE EIGHTHS BLOCK
		case 0x258e: block(metrics, canvas, left, one_quarter, 1); break; // '▎' LEFT ONE QUARTER BLOCK
		case 0x258f: block(metrics, canvas, left, one_eighth, 1); break; // '▏' LEFT ONE EIGHTH BLOCK
		case 0x2590: block(metrics, canvas, right, half, 1); break; // '▐' RIGHT HALF BLOCK
		case 0x2591: fullBlockShade(metrics, canvas, Shade::light); break; // '░'
		case 0x2592: fullBlockShade(metrics, canvas, Shade::medium); break; // '▒'
		case 0x2593: fullBlockShade(metrics, canvas, Shade::dark); break; // '▓'
		case 0x2594: block(metrics, canvas, upper, 1, one_eighth); break; // '▔' UPPER ONE EIGHTH BLOCK
		case 0x2595: block(metrics, canvas, right, one_eighth, 1); break; // '▕' RIGHT ONE EIGHTH BLOCK
		case 0x2596: quadrant(metrics, canvas, Quads{}.Bl(true)); break; // '▖'
		case 0x2597: quadrant(metrics, canvas, Quads{}.Br(true)); break; // '▗'
		case 0x2598: quadrant(metrics, canvas, Quads{}.Tl(true)); break; // '▘'
		case 0x2599: quadrant(metrics, canvas, Quads{}.Tl(true).Bl(true).Br(true)); break; // '▙'
		case 0x259a: quadrant(metrics, canvas, Quads{}.Tl(true).Br(true)); break; // '▚'
		case 0x259b: quadrant(metrics, canvas, Quads{}.Tl(true).Tr(true).Bl(true)); break; // '▛'
		case 0x259c: quadrant(metrics, canvas, Quads{}.Tl(true).Tr(true).Br(true)); break; // '▜'
		case 0x259d: quadrant(metrics, canvas, Quads{}.Tr(true)); break; // '▝'
		case 0x259e: quadrant(metrics, canvas, Quads{}.Tr(true).Bl(true)); break; // '▞'
		case 0x259f: quadrant(metrics, canvas, Quads{}.Tr(true).Bl(true).Br(true)); break; // '▟'
		default: break;
	}
	// clang-format on
}

////////////////////////////////////////////////////////////////////////////////
// powerline.zig
////////////////////////////////////////////////////////////////////////////////

// Ghostty's canvas.flipHorizontal(), applied to the path before drawing
QPainterPath flipHorizontal(const QPainterPath& path, double width) noexcept
{
	return QTransform{ -1, 0, 0, 1, width, 0 }.map(path);
}

// drawE0B1()
QPainterPath thinArrow(double float_width, double float_height) noexcept
{
	QPainterPath path{ QPointF{ 0, 0 } };
	path.lineTo(float_width, float_height / 2);
	path.lineTo(0, float_height);
	return path;
}

// powerline.zig#L235-L327: drawE0B4() (filled) and drawE0B5() (thin)
QPainterPath halfCircle(double float_width, double float_height, bool thin) noexcept
{
	// Bezier coefficient for a circular arc
	const double c{ (std::sqrt(2.0) - 1.0) * 4.0 / 3.0 };
	const double radius{ std::min(float_width, float_height / 2) };

	// Thin: short horizontal ends, so the stroke ends are cut square
	QPainterPath path{ QPointF{ 0, 0 } };
	if (thin) {
		path.lineTo(1, 0);
	}
	path.cubicTo(radius * c, 0, radius, radius - radius * c, radius, radius);
	path.lineTo(radius, float_height - radius);
	path.cubicTo(radius,
		float_height - radius + radius * c,
		radius * c,
		float_height,
		thin ? 1 : 0,
		float_height);
	if (thin) {
		path.lineTo(0, float_height);
	}
	else {
		path.closeSubpath();
	}
	return path;
}

// powerline.zig: drawE0B0() .. drawE0BF(), one line per case
void drawE0B0_E0BF(char32_t cp, Canvas& canvas, const Metrics& metrics) noexcept
{
	const double w{ static_cast<double>(metrics.cell_width) };
	const double h{ static_cast<double>(metrics.cell_height) };
	const int light_px{ Thickness::light.height(metrics.box_thickness) };

	// clang-format off
	switch (cp) {
		case 0xe0b0: canvas.triangle({ 0, 0 }, { w, h / 2 }, { 0, h }, Shade::on); break; // ''
		case 0xe0b1: canvas.strokePath(thinArrow(w, h), light_px, Shade::on); break; // ''
		case 0xe0b2: canvas.triangle({ w, 0 }, { 0, h / 2 }, { w, h }, Shade::on); break; // ''
		case 0xe0b3: canvas.strokePath(flipHorizontal(thinArrow(w, h), w), light_px, Shade::on); break; // ''
		case 0xe0b4: canvas.fillPath(halfCircle(w, h, false), Shade::on); break; // ''
		case 0xe0b5: canvas.innerStrokePath(halfCircle(w, h, true), metrics.box_thickness, Shade::on); break; // ''
		case 0xe0b6: canvas.fillPath(flipHorizontal(halfCircle(w, h, false), w), Shade::on); break; // ''
		case 0xe0b7: canvas.innerStrokePath(flipHorizontal(halfCircle(w, h, true), w), metrics.box_thickness, Shade::on); break; // ''
		case 0xe0b8: canvas.triangle({ 0, 0 }, { w, h }, { 0, h }, Shade::on); break; // ''
		case 0xe0b9: lightDiagonalUpperLeftToLowerRight(metrics, canvas); break; // ''
		case 0xe0ba: canvas.triangle({ w, 0 }, { w, h }, { 0, h }, Shade::on); break; // ''
		case 0xe0bb: lightDiagonalUpperRightToLowerLeft(metrics, canvas); break; // ''
		case 0xe0bc: canvas.triangle({ 0, 0 }, { w, 0 }, { 0, h }, Shade::on); break; // ''
		case 0xe0bd: lightDiagonalUpperRightToLowerLeft(metrics, canvas); break; // ''
		case 0xe0be: canvas.triangle({ 0, 0 }, { w, 0 }, { w, h }, Shade::on); break; // ''
		case 0xe0bf: lightDiagonalUpperLeftToLowerRight(metrics, canvas); break; // ''
		default: break;
	}
	// clang-format on
}

////////////////////////////////////////////////////////////////////////////////
// symbols_for_legacy_computing.zig: Symbols for Legacy Computing | U+1FB00...U+1FBFF
// Only the sextants and the one eighth block corners
////////////////////////////////////////////////////////////////////////////////

constexpr double one_third{ 1.0 / 3.0 };
constexpr double two_thirds{ 2.0 / 3.0 };

// symbols_for_legacy_computing.zig#L97-L127
void draw1FB00_1FB3B(char32_t cp, Canvas& canvas, const Metrics& metrics) noexcept
{
	// Ghostty's packed struct(u6), lowest bit first
	struct Sextants
	{
		bool tl;
		bool tr;
		bool ml;
		bool mr;
		bool bl;
		bool br;
	};

	Q_ASSERT(cp >= 0x1fb00 && cp <= 0x1fb3b);
	const char32_t idx{ cp - 0x1fb00 };
	// Skips empty, left half and right half, which are U+0020, U+258C and U+2590
	const char32_t bits{ idx + (idx / 0x14) + 1 };
	const Sextants sex{ (bits & 0x01) != 0,
		(bits & 0x02) != 0,
		(bits & 0x04) != 0,
		(bits & 0x08) != 0,
		(bits & 0x10) != 0,
		(bits & 0x20) != 0 };
	if (sex.tl) {
		fill(metrics, canvas, 0, half, 0, one_third);
	}
	if (sex.tr) {
		fill(metrics, canvas, half, 1, 0, one_third);
	}
	if (sex.ml) {
		fill(metrics, canvas, 0, half, one_third, two_thirds);
	}
	if (sex.mr) {
		fill(metrics, canvas, half, 1, one_third, two_thirds);
	}
	if (sex.bl) {
		fill(metrics, canvas, 0, half, two_thirds, 1);
	}
	if (sex.br) {
		fill(metrics, canvas, half, 1, two_thirds, 1);
	}
}

// symbols_for_legacy_computing.zig#L605-L623: the first four cases of draw1FB7C_1FB97()
void draw1FB7C_1FB7F(char32_t cp, Canvas& canvas, const Metrics& metrics) noexcept
{
	switch (cp) {
		case 0x1fb7c: // '🭼' LEFT AND LOWER ONE EIGHTH BLOCK
			block(metrics, canvas, left, one_eighth, 1);
			block(metrics, canvas, lower, 1, one_eighth);
			break;
		case 0x1fb7d: // '🭽' LEFT AND UPPER ONE EIGHTH BLOCK
			block(metrics, canvas, left, one_eighth, 1);
			block(metrics, canvas, upper, 1, one_eighth);
			break;
		case 0x1fb7e: // '🭾' RIGHT AND UPPER ONE EIGHTH BLOCK
			block(metrics, canvas, right, one_eighth, 1);
			block(metrics, canvas, upper, 1, one_eighth);
			break;
		case 0x1fb7f: // '🭿' RIGHT AND LOWER ONE EIGHTH BLOCK
			block(metrics, canvas, right, one_eighth, 1);
			block(metrics, canvas, lower, 1, one_eighth);
			break;
		default:
			break;
	}
}

// rect in device pixels, each edge rounded on its own, so neighbouring rects meet exactly
// at any scale (Qt < 6.12 rounds position and size separately, qtbase ce4d480379)
QRect DeviceRect(const QTransform& toDevice, QRect rect) noexcept
{
	const QPointF topLeft{ toDevice.map(QPointF{ rect.topLeft() }) };
	const QPointF bottomRight{ toDevice.map(QPointF{ static_cast<double>(rect.x() + rect.width()),
		static_cast<double>(rect.y() + rect.height()) }) };
	return QRect{ QPoint{ qRound(topLeft.x()), qRound(topLeft.y()) },
		QPoint{ qRound(bottomRight.x()) - 1, qRound(bottomRight.y()) - 1 } };
}

// World transform that makes painter coordinates device pixels
QTransform DevicePixels(const QPainter& painter) noexcept
{
	// deviceTransform() = worldTransform() * device scaling
	return (painter.worldTransform().inverted() * painter.deviceTransform()).inverted();
}

} // namespace

void FillRectDevicePixels(QPainter& painter, QRect rect, const QColor& color) noexcept
{
	const QTransform& toDevice{ painter.deviceTransform() };
	const QRect device{ DeviceRect(toDevice, rect) };
	painter.fillRect(toDevice.inverted().mapRect(QRectF{ device }), color);
}

bool IsBuiltinGlyph(char32_t ch) noexcept
{
	return (ch >= 0x2500 && ch <= 0x259F) || (ch >= 0xE0B0 && ch <= 0xE0BF)
		|| (ch >= 0x1FB00 && ch <= 0x1FB3B) || (ch >= 0x1FB7C && ch <= 0x1FB7F);
}

bool PaintBuiltinGlyph(
	QPainter& painter, QRect cellRect, char32_t ch, const QColor& color, qreal lineWidth) noexcept
{
	if (!IsBuiltinGlyph(ch)) {
		return false;
	}

	// Draw in device pixels, like Ghostty's sprites, on the same pixels as
	// FillRectDevicePixels() backgrounds
	const QTransform toDevice{ painter.deviceTransform() };
	const QRect device{ DeviceRect(toDevice, cellRect) };
	if (device.isEmpty()) {
		return true;
	}

	painter.save();
	painter.setWorldTransform(
		QTransform::fromTranslate(device.x(), device.y()) * DevicePixels(painter));
	painter.setClipRect(QRect{ 0, 0, device.width(), device.height() }, Qt::IntersectClip);
	painter.setRenderHint(QPainter::Antialiasing, false);

	// Unlike Ghostty's one-cell sprites, double width cells are filled whole
	const int boxThickness{ std::max(1, static_cast<int>(std::ceil(lineWidth * toDevice.m11()))) };
	const Metrics metrics{ device.width(), device.height(), boxThickness };
	Canvas canvas{ painter, color };

	if (ch <= 0x257F) {
		draw2500_257F(ch, canvas, metrics);
	}
	else if (ch <= 0x259F) {
		draw2580_259F(ch, canvas, metrics);
	}
	else if (ch <= 0xE0BF) {
		drawE0B0_E0BF(ch, canvas, metrics);
	}
	else if (ch <= 0x1FB3B) {
		draw1FB00_1FB3B(ch, canvas, metrics);
	}
	else {
		draw1FB7C_1FB7F(ch, canvas, metrics);
	}

	painter.restore();
	return true;
}
