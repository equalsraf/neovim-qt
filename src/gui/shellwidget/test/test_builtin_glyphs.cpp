#include <QPainter>
#include <QTest>

#include "builtin_glyphs.h"
#include "shellwidget.h"

// render(): paints the builtin glyphs in builtin_glyphs/glyphs.txt, skipping all other
// text, and compares them with golden-<scale in percent>.png. No fonts are involved, so the images
// should match on every platform. Regenerate them with UPDATE_GOLDEN=1.
//
// The widget tests paint through ShellWidget, to check the glyphs together with the cell
// backgrounds and the cursor.

constexpr char c_dataDir[]{ TEST_SOURCE_DIR "/builtin_glyphs/" };
constexpr int c_cellWidth{ 9 };
constexpr int c_cellHeight{ 19 };
constexpr qreal c_lineWidth{ 1 };

// Antialiasing may differ slightly between platforms and Qt versions
constexpr int c_tolerance{ 1 };

class TestBuiltinGlyphs : public QObject
{
	Q_OBJECT

private slots:
	void render_data();
	void render();
	void widgetBackground_data();
	void widgetBackground();
	void cursorColors();
	void cursorOverhang();
};

// ShellWidget with access to the cursor
class Shell : public ShellWidget
{
public:
	using ShellWidget::setNeovimCursor;
	Cursor& cursor() noexcept { return m_cursor; }
};

static QString DataFile(const QString& name)
{
	return QString::fromUtf8(c_dataDir) + name;
}

static QImage Render(qreal scale)
{
	QFile file{ DataFile("glyphs.txt") };
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const QStringList lines{ QString::fromUtf8(file.readAll()).split('\n') };

	int columns{ 0 };
	for (const QString& line : lines) {
		columns = qMax(columns, static_cast<int>(line.toUcs4().size()));
	}

	QImage image{ QSize{ columns * c_cellWidth, static_cast<int>(lines.size()) * c_cellHeight }
			* scale,
		QImage::Format_ARGB32_Premultiplied };
	image.setDevicePixelRatio(scale);
	image.fill(Qt::black);

	QPainter painter{ &image };
	for (int row = 0; row < lines.size(); row++) {
		const auto chars{ lines[row].toUcs4() };
		for (int col = 0; col < chars.size(); col++) {
			const QRect cell{ col * c_cellWidth, row * c_cellHeight, c_cellWidth, c_cellHeight };
			PaintBuiltinGlyph(painter, cell, chars[col], Qt::white, c_lineWidth);
		}
	}
	return image;
}

// Sets the font size that gives cells of the given width, if the default font has one
static void SetCellWidth(ShellWidget& shell, int width)
{
	QFont font{ ShellWidget::getDefaultFontFamily() };
	for (int pixelSize = 8; pixelSize <= 40 && shell.cellSize().width() != width; pixelSize++) {
		font.setPixelSize(pixelSize);
		shell.setShellFont(font, ShellWidget::FontOption::Force | ShellWidget::FontOption::Quiet);
	}
}

// Renders the widget onto magenta, so anything left unpainted shows
static QImage RenderWidget(QWidget& widget, qreal scale)
{
	QImage image{ widget.size() * scale, QImage::Format_ARGB32_Premultiplied };
	image.setDevicePixelRatio(scale);
	image.fill(Qt::magenta);
	widget.render(&image);
	return image;
}

// Shows the shell, focused, with a green on blue cursor. False if it can't get focus.
static bool ShowWithCursor(Shell& shell, int cursorColumn)
{
	shell.cursor().SetColor(
		HighlightAttribute{ Qt::green, Qt::blue, {}, false, false, false, false, false, false });
	shell.setNeovimCursor(0, cursorColumn);
	shell.show();
	shell.activateWindow();
	shell.setFocus();
	return QTest::qWaitForWindowActive(&shell) && shell.hasFocus();
}

// One cell of the first row
static QImage RenderCell(Shell& shell, int column)
{
	const QSize cell{ shell.cellSize() };
	return RenderWidget(shell, 1.0).copy(QRect{ QPoint{ column * cell.width(), 0 }, cell });
}

void TestBuiltinGlyphs::render_data()
{
	QTest::addColumn<qreal>("scale");
	QTest::newRow("1x") << 1.0;
	QTest::newRow("1.5x") << 1.5;
	QTest::newRow("2x") << 2.0;
}

void TestBuiltinGlyphs::render()
{
	QFETCH(qreal, scale);

	const QImage actual{ Render(scale) };
	QVERIFY(!actual.isNull());

	const int percent{ qRound(scale * 100) };
	const QString golden{ DataFile(QStringLiteral("golden-%1.png").arg(percent)) };
	if (qEnvironmentVariableIsSet("UPDATE_GOLDEN")) {
		QVERIFY(actual.save(golden));
		return;
	}

	const QImage expected{ golden };
	QVERIFY2(!expected.isNull(), qPrintable(golden));
	QCOMPARE(actual.size(), expected.size());

	int differing{ 0 };
	for (int y = 0; y < actual.height(); y++) {
		for (int x = 0; x < actual.width(); x++) {
			const QRgb a{ actual.pixel(x, y) };
			const QRgb e{ expected.pixel(x, y) };
			if (qAbs(qRed(a) - qRed(e)) > c_tolerance || qAbs(qGreen(a) - qGreen(e)) > c_tolerance
				|| qAbs(qBlue(a) - qBlue(e)) > c_tolerance) {
				differing++;
			}
		}
	}

	if (differing > 0) {
		const QString saved{ QDir::temp().filePath(
			QStringLiteral("golden-%1-actual.png").arg(percent)) };
		actual.save(saved);
		qWarning() << differing << "pixels differ from" << golden << "- actual image:" << saved;
	}
	QCOMPARE(differing, 0);
}

void TestBuiltinGlyphs::widgetBackground_data()
{
	// Fractional scales round cell edges differently; sweep them so some hit a mid-pixel
	// edge whatever the default font's cell size is
	QTest::addColumn<qreal>("scale");
	for (int i = 0; i <= 40; i++) {
		const qreal scale{ 1.0 + i * 0.05 };
		QTest::newRow(qPrintable(QStringLiteral("%1x").arg(scale))) << scale;
	}
}

// A translucent shade shows any pixel the cell background didn't cover
void TestBuiltinGlyphs::widgetBackground()
{
	QFETCH(qreal, scale);

	// 13px cells at 1.7× left a pixel between cell backgrounds on Qt 6.11
	Shell shell;
	SetCellWidth(shell, 13);
	shell.setBackground(Qt::black);
	shell.setForeground(Qt::white);
	shell.resizeShell(1, 20);
	shell.resize(shell.sizeHint());
	shell.put(QString{ 20, QChar{ 0x2591 } }, 0, 0);

	// White on black: every painted pixel is grey. Skip the partly covered last device
	// pixel when the widget ends mid-pixel
	const QImage image{ RenderWidget(shell, scale) };
	const int width{ static_cast<int>(shell.width() * scale) };
	const int height{ static_cast<int>(shell.height() * scale) };
	int unpainted{ 0 };
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			const QRgb pixel{ image.pixel(x, y) };
			if (qRed(pixel) != qGreen(pixel) || qBlue(pixel) != qGreen(pixel)) {
				unpainted++;
			}
		}
	}
	QCOMPARE(unpainted, 0);
}

// Under a focused cursor, the glyph is painted in the cursor's colors only
void TestBuiltinGlyphs::cursorColors()
{
	auto renderCursorCell = [](QColor cellForeground)
	{
		Shell shell;
		shell.setBackground(Qt::black);
		shell.resizeShell(1, 4);
		shell.resize(shell.sizeHint());
		shell.put(QString{ 4, QChar{ 0x2591 } }, 0, 0, cellForeground);
		return ShowWithCursor(shell, 0) ? RenderCell(shell, 0) : QImage{};
	};

	const QImage blue{ renderCursorCell(Qt::blue) };
	const QImage red{ renderCursorCell(Qt::red) };
	if (blue.isNull() || red.isNull()) {
		QSKIP("The window couldn't get focus");
	}
	QCOMPARE(blue, red);
}

// A font glyph wider than its cell keeps its overhang when the cursor is on it
void TestBuiltinGlyphs::cursorOverhang()
{
	// The cell right of the text, with the cursor on the text or away from it
	auto renderNextCell = [](const QString& text, int cursorColumn)
	{
		Shell shell;
		shell.setBackground(Qt::black);
		shell.resizeShell(1, 4);
		shell.resize(shell.sizeHint());
		shell.put(text, 0, 0, Qt::white, {}, {}, /*bold*/ false, /*italic*/ true);
		return ShowWithCursor(shell, cursorColumn) ? RenderCell(shell, 1) : QImage{};
	};

	// Italic symbols overhang in most fonts
	for (const QString& text : { QStringLiteral("\u26A0"), QStringLiteral("\u2605") }) {
		const QImage away{ renderNextCell(text, 3) };
		if (away.isNull()) {
			QSKIP("The window couldn't get focus");
		}
		QImage empty{ away.size(), away.format() };
		empty.fill(Qt::black);
		if (away != empty) {
			QCOMPARE(renderNextCell(text, 0), away);
			return;
		}
	}
	QSKIP("No test glyph overhangs its cell in the default font");
}

QTEST_MAIN(TestBuiltinGlyphs)
#include "test_builtin_glyphs.moc"
