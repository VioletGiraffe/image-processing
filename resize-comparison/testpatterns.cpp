#include "testpatterns.h"

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace
{
	[[nodiscard]] inline QRgb gray(double value01) noexcept
	{
		const int v = static_cast<int>(std::clamp(value01, 0.0, 1.0) * 255.0 + 0.5);
		return qRgb(v, v, v);
	}
}

QImage TestPatterns::zonePlate(int size)
{
	QImage img{ size, size, QImage::Format_RGB32 };
	const double center = (size - 1) / 2.0;
	const double radius = size / 2.0;

	for (int y = 0; y < size; ++y)
	{
		QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
		const double dy = y - center;
		for (int x = 0; x < size; ++x)
		{
			const double dx = x - center;
			// Instantaneous frequency pi * r / radius: exactly Nyquist at r == radius
			const double phase = std::numbers::pi * (dx * dx + dy * dy) / (2.0 * radius);
			line[x] = gray(0.5 + 0.5 * std::cos(phase));
		}
	}

	return img;
}

QImage TestPatterns::siemensStar(int size)
{
	QImage img{ size, size, QImage::Format_RGB32 };
	const double center = (size - 1) / 2.0;
	constexpr int spokes = 72;
	constexpr int subSamples = 3; // 3x3 supersampling; the pattern's frequency is unbounded at the center

	for (int y = 0; y < size; ++y)
	{
		QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
		for (int x = 0; x < size; ++x)
		{
			double sum = 0.0;
			for (int sy = 0; sy < subSamples; ++sy)
			{
				const double dy = y + (sy + 0.5) / subSamples - 0.5 - center;
				for (int sx = 0; sx < subSamples; ++sx)
				{
					const double dx = x + (sx + 0.5) / subSamples - 0.5 - center;
					if (dx * dx + dy * dy < 1.0)
						sum += 0.5;
					else
						sum += 0.5 + 0.5 * std::cos(spokes * std::atan2(dy, dx));
				}
			}
			line[x] = gray(sum / (subSamples * subSamples));
		}
	}

	return img;
}

QImage TestPatterns::checkerboard(int size)
{
	QImage img{ size, size, QImage::Format_RGB32 };
	const int half = size / 2;

	for (int y = 0; y < size; ++y)
	{
		QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
		for (int x = 0; x < size; ++x)
		{
			const int cell = 1 << ((y >= half ? 2 : 0) + (x >= half ? 1 : 0)); // 1, 2 / 4, 8
			line[x] = (((x / cell) + (y / cell)) & 1) ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
		}
	}

	return img;
}

QImage TestPatterns::textSample(int size)
{
	QImage img{ size, size, QImage::Format_RGB32 };
	img.fill(Qt::white);

	QPainter p{ &img };
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setPen(Qt::black);

	QFont font = QGuiApplication::font();
	const int margin = size / 40;
	const int contentSize = size - 2 * margin; // width and height

	const auto lineText = [](int pixelSize) {
		return QStringLiteral("%1 px: The quick brown fox jumps over the lazy dog 0123456789 !@#$%").arg(pixelSize);
	};
	const auto lineAdvance = [](int pixelSize) { return pixelSize + pixelSize / 3; };

	// The largest line that fits the width; text width is close enough to proportional to the pixel size
	static constexpr int measuredPixelSize = 100;
	font.setPixelSize(measuredPixelSize);
	const double widthPerPixelSize = QFontMetricsF{ font }.horizontalAdvance(lineText(measuredPixelSize)) / measuredPixelSize;
	static constexpr int smallestPixelSize = 6;
	int largestPixelSize = std::max(smallestPixelSize, static_cast<int>(contentSize / widthPerPixelSize));

	// Each line is the previous one scaled by ratio, and at least 1 px smaller; lines past the height are dropped
	const auto ladder = [&](int firstPixelSize, double ratio) {
		std::vector<int> pixelSizes;
		int height = 0;
		for (int pixelSize = firstPixelSize; pixelSize >= smallestPixelSize;
			 pixelSize = std::min(pixelSize - 1, static_cast<int>(std::lround(pixelSize * ratio))))
		{
			height += lineAdvance(pixelSize);
			if (height > contentSize)
				break;
			pixelSizes.push_back(pixelSize);
		}
		return pixelSizes;
	};

	const auto reachesSmallest = [](const std::vector<int>& pixelSizes) { return !pixelSizes.empty() && pixelSizes.back() == smallestPixelSize; };

	// Where 1 px steps from the widest line leave the height unfilled, the ladder starts larger and its top lines run past the right edge
	while (reachesSmallest(ladder(largestPixelSize + 1, 1.0)))
		++largestPixelSize;

	// Otherwise the gentlest ratio whose ladder reaches the smallest size within the height
	std::vector<int> pixelSizes = ladder(largestPixelSize, 1.0);
	for (double ratio = 0.995; ratio > 0.5 && !reachesSmallest(pixelSizes); ratio -= 0.005)
		pixelSizes = ladder(largestPixelSize, ratio);

	int y = margin;
	for (const int pixelSize : pixelSizes)
	{
		font.setPixelSize(pixelSize);
		p.setFont(font);
		y += lineAdvance(pixelSize);
		p.drawText(margin, y, lineText(pixelSize));
	}

	return img;
}

QImage TestPatterns::edgesAndLines(int size)
{
	QImage img{ size, size, QImage::Format_RGB32 };

	for (int y = 0; y < size; ++y)
	{
		QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
		for (int x = 0; x < size; ++x)
			line[x] = gray(static_cast<double>(x) / (size - 1));
	}

	QPainter p{ &img };

	// Aliased bars of growing width: black over the light half, white over the dark half
	int x = size / 16;
	for (int barWidth = 1; barWidth <= 4; ++barWidth)
	{
		p.fillRect(x, size / 16, barWidth, size * 3 / 8, Qt::black);
		p.fillRect(x + size / 2, size / 16, barWidth, size * 3 / 8, Qt::white);
		x += barWidth + size / 64 + 4;
	}

	p.setRenderHint(QPainter::Antialiasing);

	// Near-horizontal 1px line fan: the staircase test
	p.setPen(QPen{ Qt::black, 1.0 });
	const double fanLength = size * 0.42;
	for (int k = 0; k < 8; ++k)
	{
		const double angle = k * 1.5 * std::numbers::pi / 180.0;
		const QPointF from{ size * 0.04, size * 0.55 + k * size * 0.05 };
		p.drawLine(from, from + QPointF{ fanLength * std::cos(angle), fanLength * std::sin(angle) });
	}

	// Sharp-edged disc and a thin ring on the gradient: a ringing detector
	p.setPen(Qt::NoPen);
	p.setBrush(Qt::black);
	p.drawEllipse(QPointF{ size * 0.72, size * 0.72 }, size * 0.13, size * 0.13);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen{ Qt::white, size / 100.0 });
	p.drawEllipse(QPointF{ size * 0.72, size * 0.72 }, size * 0.18, size * 0.18);

	return img;
}
