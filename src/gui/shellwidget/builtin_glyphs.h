#pragma once

#include <QColor>
#include <QRect>

class QPainter;

/// True for the characters PaintBuiltinGlyph() paints: box drawing, block elements, certain
/// powerline glyphs, sextants and one eighth block corners.
bool IsBuiltinGlyph(char32_t ch) noexcept;

/// Paints a built-in glyph ch to fill cellRect.
/// Returns false for any other character, painting nothing.
///
/// lineWidth: the font's underline thickness in logical pixels. Light lines are that,
/// rounded up to whole device pixels; heavy lines are twice that.
bool PaintBuiltinGlyph(
	QPainter& painter, QRect cellRect, char32_t ch, const QColor& color, qreal lineWidth) noexcept;

/// QPainter::fillRect(), with each edge of rect rounded to device pixels the way
/// PaintBuiltinGlyph() rounds cells, so backgrounds and glyphs cover the same pixels.
void FillRectDevicePixels(QPainter& painter, QRect rect, const QColor& color) noexcept;
