#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils
RESTORE_COMPILER_WARNINGS

#include "resize/qimage_resize.h"
#include "simd_levels.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QImage>
#include <QSize>
RESTORE_COMPILER_WARNINGS

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <utility>

namespace
{
	using ImageProcessing::AlphaKind;

	struct FormatMapping
	{
		QImage::Format format;
		const char* name;
		uint8_t channels;
		uint8_t bytesPerChannel;
		uint8_t pixelStrideBytes;
		AlphaKind alphaKind = AlphaKind::Straight;
	};

	constexpr FormatMapping mappedFormats[] = {
		{ QImage::Format_Grayscale8, "Grayscale8", 1, 1, 1 },
		{ QImage::Format_Grayscale16, "Grayscale16", 1, 2, 2 },
		{ QImage::Format_RGB888, "RGB888", 3, 1, 3 },
		{ QImage::Format_RGB32, "RGB32", 3, 1, 4 },
		{ QImage::Format_ARGB32, "ARGB32", 4, 1, 4 },
		{ QImage::Format_ARGB32_Premultiplied, "ARGB32_Premultiplied", 4, 1, 4, AlphaKind::Premultiplied },
		{ QImage::Format_RGBA8888, "RGBA8888", 4, 1, 4 },
		{ QImage::Format_RGBA8888_Premultiplied, "RGBA8888_Premultiplied", 4, 1, 4, AlphaKind::Premultiplied },
		{ QImage::Format_RGBA64, "RGBA64", 4, 2, 8 },
		{ QImage::Format_RGBX64, "RGBX64", 3, 2, 8 },
	};

	constexpr QImage::Format unmappedFormats[] = {
		QImage::Format_Mono,
		QImage::Format_Indexed8, // Palette indices, not levels
		QImage::Format_RGB16,
		QImage::Format_RGB666,
		QImage::Format_BGR30,
		QImage::Format_RGBX8888,
	};

	// 9 columns pads the row in the 1- and 3-byte pixel formats: Qt aligns bytesPerLine to 4 bytes, so a stride mistake shows up there.
	constexpr int testWidth = 9;
	constexpr int testHeight = 5;

	[[nodiscard]] size_t logicalRowBytes(const QImage& image)
	{
		return static_cast<size_t>(image.width()) * ImageProcessing::imageView<true>(image).pixelStrideBytes;
	}

	// Writes every logical pixel byte, leaving Qt's row padding alone.
	void writeBytePattern(QImage& image)
	{
		const size_t rowBytes = logicalRowBytes(image);
		for (int y = 0; y < image.height(); ++y)
		{
			uint8_t* row = image.scanLine(y);
			for (size_t byte = 0; byte < rowBytes; ++byte)
				row[byte] = static_cast<uint8_t>((byte * 37 + static_cast<size_t>(y) * 71 + 19) & 0xff);
		}
	}

	// Unary + on every byte compared: Catch2 renders uint8_t as a character.
	void requireLogicalBytesEqual(const QImage& actual, const QImage& expected)
	{
		REQUIRE(actual.size() == expected.size());
		REQUIRE(actual.format() == expected.format());

		const size_t rowBytes = logicalRowBytes(expected);
		for (int y = 0; y < expected.height(); ++y)
		{
			const uint8_t* actualRow = actual.constScanLine(y);
			const uint8_t* expectedRow = expected.constScanLine(y);
			for (size_t byte = 0; byte < rowBytes; ++byte)
			{
				CAPTURE(y, byte);
				CHECK(+actualRow[byte] == +expectedRow[byte]);
			}
		}
	}

	struct AlphaFormat
	{
		QImage::Format straight;
		QImage::Format premultiplied;
		const char* name;
	};

	constexpr AlphaFormat alphaFormats[] = {
		{ QImage::Format_ARGB32, QImage::Format_ARGB32_Premultiplied, "ARGB32" },
		{ QImage::Format_RGBA8888, QImage::Format_RGBA8888_Premultiplied, "RGBA8888" },
	};

	// Catmull-Rom upscaling, Lanczos3 downscaling, and the unscaled copy
	struct AlphaResizeGeometry
	{
		QSize source;
		QSize dest;
		const char* name;
	};

	constexpr AlphaResizeGeometry alphaResizeGeometries[] = {
		{ { 12, 4 }, { 37, 9 }, "upscale" },
		{ { 40, 6 }, { 13, 3 }, "downscale" },
		{ { 12, 4 }, { 12, 4 }, "unscaled" },
	};

	// Resizes a source made at each geometry's size into a dest of the source's format, at each SIMD level of this CPU, and checks every destination pixel.
	// QImage::pixel returns the stored value for every alpha format: a premultiplied pixel stays premultiplied.
	void checkAlphaResizePixels(const AlphaFormat& format, const std::function<QImage(QSize)>& makeSource, const std::function<void(QRgb)>& checkPixel)
	{
		for (const AlphaResizeGeometry& geometry : alphaResizeGeometries)
		{
			for (const ImageProcessing::SimdLevel simdLevel : supportedSimdLevels())
			{
				CAPTURE(geometry.name, ImageProcessing::simdLevelName(simdLevel));

				const QImage source = makeSource(geometry.source);
				QImage dest(geometry.dest, source.format());
				REQUIRE(ImageProcessing::resize(dest, source, {}, {}, ImageProcessing::ResizeKernel::Auto, simdLevel));
				CHECK(dest.format() == format.premultiplied);

				for (int y = 0; y < dest.height(); ++y)
				{
					for (int x = 0; x < dest.width(); ++x)
					{
						CAPTURE(x, y);
						checkPixel(dest.pixel(x, y));
					}
				}
			}
		}
	}
}

TEST_CASE("Mapped QImage formats produce the matching image view", "[resize][qimage]")
{
	for (const FormatMapping& mapping : mappedFormats)
	{
		CAPTURE(mapping.name);

		QImage image(testWidth, testHeight, mapping.format);
		REQUIRE(!image.isNull());

		const auto view = ImageProcessing::imageView<true>(std::as_const(image));

		CHECK(view.width == static_cast<uint64_t>(testWidth));
		CHECK(view.height == static_cast<uint64_t>(testHeight));
		CHECK(+view.channels == +mapping.channels);
		CHECK(+view.bytesPerChannel == +mapping.bytesPerChannel);
		CHECK(+view.pixelStrideBytes == +mapping.pixelStrideBytes);
		CHECK(view.alphaKind == mapping.alphaKind);
		CHECK(view.bytesPerLine == static_cast<size_t>(image.bytesPerLine()));
		CHECK(view.data == image.constBits());

		// Cross-checked against Qt: the stride must step a whole pixel, RGB32 included, where one byte belongs to no channel.
		CHECK(+mapping.pixelStrideBytes == image.depth() / 8);

		const auto mutableView = ImageProcessing::imageView<false>(image);
		CHECK(mutableView.width == view.width);
		CHECK(mutableView.height == view.height);
		CHECK(+mutableView.channels == +view.channels);
		CHECK(+mutableView.bytesPerChannel == +view.bytesPerChannel);
		CHECK(+mutableView.pixelStrideBytes == +view.pixelStrideBytes);
		CHECK(mutableView.alphaKind == view.alphaKind);
		CHECK(mutableView.bytesPerLine == view.bytesPerLine);
		CHECK(mutableView.data == image.bits());
	}
}

TEST_CASE("A format with no view resizes nothing and reports failure", "[resize][qimage][validation]")
{
	auto requireNoView = [](const QImage& image)
	{
		const auto view = ImageProcessing::imageView<true>(image);
		CHECK(view.data == nullptr);
		CHECK(view.width == 0);
		CHECK(view.height == 0);

		QImage source(testWidth, testHeight, QImage::Format_ARGB32);
		source.fill(Qt::red);

		QImage dest(4, 3, QImage::Format_ARGB32);
		dest.fill(Qt::green);
		const QImage untouched = dest.copy();

		CHECK(!ImageProcessing::resize(dest, image));
		CHECK(dest == untouched);

		// Both roles: the bridge tests the source view and the destination view separately.
		QImage unsupportedDest(4, 3, image.format());
		CHECK(!ImageProcessing::resize(unsupportedDest, source));
	};

	SECTION("Unmapped pixel formats")
	{
		for (const QImage::Format format : unmappedFormats)
		{
			CAPTURE(format);
			QImage image(testWidth, testHeight, format);
			REQUIRE(!image.isNull());
			image.fill(0);
			requireNoView(image);
		}
	}

	SECTION("A null image")
	{
		requireNoView(QImage());
	}
}

TEST_CASE("Two-byte channels resize nothing and report failure", "[resize][qimage][validation]")
{
	for (const FormatMapping& mapping : mappedFormats)
	{
		if (mapping.bytesPerChannel == 1)
			continue;

		CAPTURE(mapping.name);

		QImage source(testWidth, testHeight, mapping.format);
		REQUIRE(!source.isNull());
		writeBytePattern(source);

		QImage dest(4, 3, mapping.format);
		dest.fill(0);
		const QImage untouched = dest.copy();

		CHECK(!ImageProcessing::resize(dest, source));
		CHECK(dest == untouched);
	}
}

TEST_CASE("resizeWithQtFallback falls back to QImage::scaled where resize() fails", "[resize][qimage]")
{
	using ImageProcessing::ResizeKernel;

	QImage source(testWidth, testHeight, QImage::Format_RGBA64); // Two-byte channels: resize() refuses them
	REQUIRE(!source.isNull());
	writeBytePattern(source);
	const QRect srcRect{ 1, 1, 6, 3 };
	const QImage region = source.copy(srcRect);

	const struct {
		QSize destSize;
		ResizeKernel kernel;
		Qt::TransformationMode expectedMode;
	} cases[] = {
		{ { 4, 3 }, ResizeKernel::Auto, Qt::SmoothTransformation },
		{ { 4, 3 }, ResizeKernel::NearestNeighbor, Qt::FastTransformation },
		{ { 4, 3 }, ResizeKernel::Area, Qt::SmoothTransformation },
		{ { 4, 3 }, ResizeKernel::CatmullRom, Qt::SmoothTransformation },
		{ { 4, 3 }, ResizeKernel::Lanczos3, Qt::SmoothTransformation },
		{ { 18, 9 }, ResizeKernel::Auto, Qt::SmoothTransformation },
		{ { 18, 9 }, ResizeKernel::NearestNeighbor, Qt::FastTransformation },
		{ { 18, 9 }, ResizeKernel::Area, Qt::SmoothTransformation },
		{ { 18, 9 }, ResizeKernel::CatmullRom, Qt::SmoothTransformation },
		{ { 18, 9 }, ResizeKernel::Lanczos3, Qt::SmoothTransformation },
	};

	// The magnifying cases tell the modes apart only if their results differ
	REQUIRE(region.scaled(18, 9, Qt::IgnoreAspectRatio, Qt::FastTransformation) != region.scaled(18, 9, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));

	for (const auto& [destSize, kernel, expectedMode] : cases)
	{
		CAPTURE(destSize.width(), destSize.height(), static_cast<int>(kernel));
		QImage dest(destSize, QImage::Format_RGBA64);
		ImageProcessing::resizeWithQtFallback(dest, source, srcRect, {}, kernel);
		CHECK(dest == region.scaled(destSize, Qt::IgnoreAspectRatio, expectedMode));
	}
}

TEST_CASE("resizeWithQtFallback resizes through resize() where it can", "[resize][qimage]")
{
	QImage source(testWidth, testHeight, QImage::Format_ARGB32);
	writeBytePattern(source);

	QImage expected(4, 3, QImage::Format_ARGB32);
	REQUIRE(ImageProcessing::resize(expected, source));

	QImage dest(4, 3, QImage::Format_ARGB32);
	ImageProcessing::resizeWithQtFallback(dest, source);
	CHECK(dest == expected);
}

TEST_CASE("A destination view detaches but a source view does not", "[resize][qimage]")
{
	QImage source(testWidth, testHeight, QImage::Format_ARGB32);
	source.fill(QColor(10, 20, 30, 40));

	SECTION("The destination stops sharing before the resize writes")
	{
		QImage dest(4, 3, QImage::Format_ARGB32);
		dest.fill(QColor(200, 210, 220, 230));

		const QImage shared = dest;
		REQUIRE(shared.constBits() == dest.constBits());
		const QImage sharedContentBefore = dest.copy();

		REQUIRE(ImageProcessing::resize(dest, source));

		CHECK(shared.constBits() != dest.constBits());
		CHECK(shared == sharedContentBefore);
		CHECK(dest != sharedContentBefore);
	}

	SECTION("The source keeps sharing")
	{
		const QImage shared = source;
		QImage dest(4, 3, QImage::Format_ARGB32);

		REQUIRE(ImageProcessing::resize(dest, source));

		CHECK(shared.constBits() == source.constBits());
	}
}

// Straight alpha comes out premultiplied, rounded as Qt's own conversion rounds it
TEST_CASE("An identity resize through the bridge reproduces every logical byte", "[resize][qimage]")
{
	for (const FormatMapping& mapping : mappedFormats)
	{
		if (mapping.bytesPerChannel != 1) // The resizer takes one-byte channels only
			continue;

		CAPTURE(mapping.name);

		QImage source(testWidth, testHeight, mapping.format);
		REQUIRE(!source.isNull());
		writeBytePattern(source);

		QImage dest(testWidth, testHeight, mapping.format);
		dest.fill(0);

		REQUIRE(ImageProcessing::resize(dest, source));
		requireLogicalBytesEqual(dest, source.convertToFormat(ImageProcessing::premultipliedFormat(mapping.format)));
	}
}

TEST_CASE("Transparent pixels contribute no color to a straight-alpha resize", "[resize][qimage][alpha]")
{
	for (const AlphaFormat& format : alphaFormats)
	{
		CAPTURE(format.name);

		// Opaque red next to fully transparent green: premultiplied filtering leaves no green anywhere
		const auto makeSource = [&format](QSize size) {
			QImage source(size, format.straight);
			for (int y = 0; y < size.height(); ++y)
			{
				for (int x = 0; x < size.width(); ++x)
					source.setPixel(x, y, x < size.width() / 2 ? qRgba(255, 0, 0, 255) : qRgba(0, 255, 0, 0));
			}
			return source;
		};

		int edgePixels = 0;
		checkAlphaResizePixels(format, makeSource, [&edgePixels](QRgb pixel) {
			CHECK(qGreen(pixel) == 0);
			CHECK(qBlue(pixel) == 0);
			CHECK(qRed(pixel) <= qAlpha(pixel));
			if (qAlpha(pixel) > 0 && qAlpha(pixel) < 255)
				++edgePixels;
		});

		CHECK(edgePixels > 0);
	}
}

// Negative filter lobes can push color above alpha
TEST_CASE("Premultiplied resize output keeps every color channel within alpha", "[resize][qimage][alpha]")
{
	for (const AlphaFormat& format : alphaFormats)
	{
		CAPTURE(format.name);

		// Opaque black, transparent, opaque white: black under a negative lobe lowers alpha but not color
		const auto makeSource = [&format](QSize size) {
			constexpr QRgb pattern[] = { qRgba(0, 0, 0, 255), qRgba(0, 0, 0, 0), qRgba(255, 255, 255, 255) };
			QImage source(size, format.premultiplied);
			for (int y = 0; y < size.height(); ++y)
			{
				for (int x = 0; x < size.width(); ++x)
					source.setPixel(x, y, pattern[x % 3]);
			}
			return source;
		};

		checkAlphaResizePixels(format, makeSource, [](QRgb pixel) {
			CHECK(qRed(pixel) <= qAlpha(pixel));
			CHECK(qGreen(pixel) <= qAlpha(pixel));
			CHECK(qBlue(pixel) <= qAlpha(pixel));
		});
	}
}
