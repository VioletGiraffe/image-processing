#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include "qtcore_helpers/catch_qt.hpp" // qtutils
RESTORE_COMPILER_WARNINGS

#include "resize/cimageresizer.h"

#include "threading/cthreadpool.h"
#include "threading/thread_helpers.h"

DISABLE_COMPILER_WARNINGS
#include <QImage>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace
{
	using ImageProcessing::AlphaKind;
	using ImageProcessing::ImageView;
	using ImageProcessing::SimdLevel;

	struct BenchmarkImage
	{
		BenchmarkImage(uint64_t imageWidth, uint64_t imageHeight, uint8_t channelCount, uint8_t pixelStride) :
			width(imageWidth),
			height(imageHeight),
			channels(channelCount),
			pixelStrideBytes(pixelStride),
			bytesPerLine(static_cast<size_t>(width) * pixelStrideBytes),
			dataSize(static_cast<size_t>(height) * bytesPerLine),
			data(std::make_unique_for_overwrite<uint8_t[]>(dataSize))
		{
		}

		// Straight alpha, as in Format_RGBA8888: fillPhotoLikeContent lets color exceed alpha
		[[nodiscard]] ImageView<true> constView() const noexcept
		{
			return { width, height, channels, AlphaKind::Straight, 1, pixelStrideBytes, bytesPerLine, data.get() };
		}

		[[nodiscard]] ImageView<false> mutableView() noexcept
		{
			return { width, height, channels, AlphaKind::Premultiplied, 1, pixelStrideBytes, bytesPerLine, data.get() };
		}

		uint64_t width;
		uint64_t height;
		uint8_t channels;
		uint8_t pixelStrideBytes;
		size_t bytesPerLine;
		size_t dataSize;
		std::unique_ptr<uint8_t[]> data;
	};

	// Photo-like content: mostly smooth, with hard edges, plus fine detail. A uniform fill leaves the clamp
	// branches perfectly predicted and every filter tap identical, so it measures a case no real image produces.
	void fillPhotoLikeContent(BenchmarkImage& image)
	{
		constexpr double smoothCycles = 3.5;
		constexpr int smoothAmplitude = 60;
		constexpr uint64_t blocksPerAxis = 24;
		constexpr int blockAmplitude = 48;
		constexpr int channelOffsets[4] = { 0, -20, 20, 10 };

		// Feature sizes are relative to the image, so every scenario gets comparable structure per unit of output
		const auto buildAxisTerms = [](uint64_t size)
			{
				auto terms = std::make_unique_for_overwrite<int[]>(static_cast<size_t>(size));
				for (uint64_t i = 0; i < size; ++i)
				{
					const double phase = 2.0 * std::numbers::pi * smoothCycles * static_cast<double>(i) / static_cast<double>(size);
					terms[i] = static_cast<int>(std::lround(smoothAmplitude * std::sin(phase)));
				}
				return terms;
			};

		const auto rowTerms = buildAxisTerms(image.height);
		const auto columnTerms = buildAxisTerms(image.width);

		// Rounding the block size to a power of two keeps the checkerboard index a shift
		const int blockShiftX = std::bit_width(std::max<uint64_t>(image.width / blocksPerAxis, 1)) - 1;
		const int blockShiftY = std::bit_width(std::max<uint64_t>(image.height / blocksPerAxis, 1)) - 1;

		for (uint64_t y = 0; y < image.height; ++y)
		{
			uint8_t* row = image.data.get() + static_cast<size_t>(y) * image.bytesPerLine;
			for (uint64_t x = 0; x < image.width; ++x)
			{
				const bool blockRaised = ((x >> blockShiftX) + (y >> blockShiftY)) % 2 == 0;
				const int detail = static_cast<int>((x * 37 + y * 71) & 15) - 8;
				const int value = 128 + (rowTerms[y] + columnTerms[x]) / 2 + (blockRaised ? blockAmplitude : -blockAmplitude) + detail;

				uint8_t* pixel = row + static_cast<size_t>(x) * image.pixelStrideBytes;
				for (size_t channel = 0; channel < image.channels; ++channel)
					pixel[channel] = static_cast<uint8_t>(std::clamp(value + channelOffsets[channel], 0, 255));

				// Bytes outside the logical channels carry pixel-format invariants, such as RGB32's required 0xff
				for (size_t byte = image.channels; byte < image.pixelStrideBytes; ++byte)
					pixel[byte] = 0xff;
			}
		}
	}

	// IMAGE_PROCESSING_BENCHMARK_KERNEL: catmullrom, lanczos3 or area replaces a scenario's Auto kernel; auto or unset keeps it
	ImageProcessing::ResizeKernel benchmarkedKernel(ImageProcessing::ResizeKernel scenarioKernel)
	{
		if (scenarioKernel != ImageProcessing::ResizeKernel::Auto)
			return scenarioKernel;

		const std::string name = qEnvironmentVariable("IMAGE_PROCESSING_BENCHMARK_KERNEL").toLower().toStdString();
		if (name.empty() || name == "auto")
			return scenarioKernel;
		if (name == "catmullrom")
			return ImageProcessing::ResizeKernel::CatmullRom;
		if (name == "lanczos3")
			return ImageProcessing::ResizeKernel::Lanczos3;
		if (name == "area")
			return ImageProcessing::ResizeKernel::Area;

		FAIL("IMAGE_PROCESSING_BENCHMARK_KERNEL is " << name << ", not auto, catmullrom, lanczos3 or area");
		return scenarioKernel;
	}

	void benchmarkResize(
		const char* name,
		uint64_t sourceWidth,
		uint64_t sourceHeight,
		uint64_t destWidth,
		uint64_t destHeight,
		uint8_t channels,
		uint8_t pixelStrideBytes,
		QImage::Format qImageFormat,
		CThreadPool* threadPool = nullptr,
		ImageProcessing::ResizeKernel scenarioKernel = ImageProcessing::ResizeKernel::Auto)
	{
		const ImageProcessing::ResizeKernel kernel = benchmarkedKernel(scenarioKernel);
		const bool nearestNeighbor = kernel == ImageProcessing::ResizeKernel::NearestNeighbor;
		// Area without a downscaled axis takes the nearest-neighbor path too
		const bool nearestNeighborPath = nearestNeighbor || (kernel == ImageProcessing::ResizeKernel::Area && destWidth >= sourceWidth && destHeight >= sourceHeight);

		// A section per scenario: -c "<scenario name>" runs one
		SECTION(name)
		{
			BenchmarkImage source(sourceWidth, sourceHeight, channels, pixelStrideBytes);
			fillPhotoLikeContent(source);

			const auto sourceView = source.constView();
			const QImage qImageSource(
				source.data.get(),
				static_cast<int>(sourceWidth),
				static_cast<int>(sourceHeight),
				static_cast<qsizetype>(source.bytesPerLine),
				qImageFormat);
			REQUIRE(!qImageSource.isNull());

			// An SSE4.1 run only where the default one takes the AVX2 kernels: filtered and scaled, on an AVX2 CPU.
			// report_benchmark_ratios.py matches an SSE4.1 run to its default run by the scenario name.
			// IMAGE_PROCESSING_BENCHMARK_NO_CONTROLS: only the default-level resizer runs, for comparing builds of it.
			// IMAGE_PROCESSING_BENCHMARK_CONTROLS_ONLY: only the QImage controls run: every build times them alike.
			const bool withControls = !qEnvironmentVariableIsSet("IMAGE_PROCESSING_BENCHMARK_NO_CONTROLS");
			const bool controlsOnly = qEnvironmentVariableIsSet("IMAGE_PROCESSING_BENCHMARK_CONTROLS_ONLY");
			std::vector<std::optional<SimdLevel>> simdCaps;
			if (!controlsOnly)
			{
				simdCaps.push_back(std::nullopt);
				if (withControls && !nearestNeighborPath && ImageProcessing::detectedSimdLevel() == SimdLevel::Avx2 && (sourceWidth != destWidth || sourceHeight != destHeight))
					simdCaps.push_back(SimdLevel::Sse41);
			}

			const auto resizerName = [name](std::optional<SimdLevel> simdCap) {
				const std::string levelTag = simdCap ? std::string{ " [" } + ImageProcessing::simdLevelName(*simdCap) + "]" : std::string{};
				return "CImageResizer" + levelTag + " | " + name;
			};

			ImageProcessing::ParallelForFn parallelFor;
			if (threadPool)
			{
				parallelFor = [threadPool](size_t count, const std::function<void(size_t)>& body)
				{
					threadPool->parallelFor(count, body);
				};
			}

			// The QImage controls allocate their destination inside the timed call with no way to exclude it,
			// so the resize pays destination allocation and first touch as well to keep the ratios fair.
			for (const std::optional<SimdLevel> simdCap : simdCaps)
			{
				BENCHMARK(resizerName(simdCap) + (threadPool ? " [multithreaded]" : ""))
				{
					BenchmarkImage dest(destWidth, destHeight, channels, pixelStrideBytes);
					auto destView = dest.mutableView();
					ImageProcessing::resize(destView, sourceView, {}, parallelFor, kernel, simdCap);
					return dest.data[dest.dataSize / 2];
				};
			}

			// The serial run of the same scenario provides the QImage control; report_benchmark_ratios.py matches it by stripping the suffix
			if (threadPool || !withControls)
				return;

			if (sourceWidth == destWidth && sourceHeight == destHeight)
			{
				BENCHMARK(std::string("QImage::copy | ") + name)
				{
					const QImage dest = qImageSource.copy();
					return dest.constBits()[dest.sizeInBytes() / 2];
				};
			}
			else
			{
				BENCHMARK(std::string("QImage::scaled | ") + name)
				{
					const QImage dest = qImageSource.scaled(
						static_cast<int>(destWidth),
						static_cast<int>(destHeight),
						Qt::IgnoreAspectRatio,
						nearestNeighbor ? Qt::FastTransformation : Qt::SmoothTransformation);
					return dest.constBits()[dest.sizeInBytes() / 2];
				};
			}
		}
	}
}

TEST_CASE("Common display resize scenarios", "[!benchmark][resize]")
{
	benchmarkResize("24 MP photo to 1080p viewport - RGB32", 6000, 4000, 1620, 1080, 3, 4, QImage::Format_RGB32);
	benchmarkResize("2.8 MP photo to 1920x1280 viewport - RGB32", 2048, 1365, 1920, 1280, 3, 4, QImage::Format_RGB32); // x runs of 6 and 7 taps
	benchmarkResize("4K image to 1600x900 - RGB32", 3840, 2160, 1600, 900, 3, 4, QImage::Format_RGB32); // x runs of 14 and 15 taps
	benchmarkResize("4K image to 720p - RGB32", 3840, 2160, 1280, 720, 3, 4, QImage::Format_RGB32); // x runs of 17 taps
	benchmarkResize("720p image to 4K - RGBA32", 1280, 720, 3840, 2160, 4, 4, QImage::Format_RGBA8888);
	benchmarkResize("720p image to 4K - RGB32", 1280, 720, 3840, 2160, 3, 4, QImage::Format_RGB32);
	benchmarkResize("1080p to 240p thumbnail - RGB32", 1920, 1080, 426, 240, 3, 4, QImage::Format_RGB32);
	benchmarkResize("1080p to 120 px wide thumbnail - RGB32", 1920, 1080, 120, 68, 3, 4, QImage::Format_RGB32);
	benchmarkResize("21 MP photo to 175 px wide thumbnail - RGB32", 5600, 3744, 175, 117, 3, 4, QImage::Format_RGB32);
	benchmarkResize("4K to 200 px wide - RGB32", 3840, 2160, 200, 113, 3, 4, QImage::Format_RGB32); // the filtered counterpart of the nearest-neighbor row
	benchmarkResize("4K to 200 px wide - RGBA32", 3840, 2160, 200, 113, 4, 4, QImage::Format_RGBA8888);
	benchmarkResize("256x144 to 128x72 - RGB32", 256, 144, 128, 72, 3, 4, QImage::Format_RGB32);
	benchmarkResize("256x144 to 128x72 - RGBA32", 256, 144, 128, 72, 4, 4, QImage::Format_RGBA8888);
	benchmarkResize("1080p image at native size - RGB32", 1920, 1080, 1920, 1080, 3, 4, QImage::Format_RGB32);
}

TEST_CASE("Common pixel layouts", "[!benchmark][resize]")
{
	benchmarkResize("4K to 1080p - Grayscale8", 3840, 2160, 1920, 1080, 1, 1, QImage::Format_Grayscale8);
	benchmarkResize("4K to 1080p - RGB24", 3840, 2160, 1920, 1080, 3, 3, QImage::Format_RGB888);
	benchmarkResize("4K to 1080p - RGB32", 3840, 2160, 1920, 1080, 3, 4, QImage::Format_RGB32);
	benchmarkResize("4K to 1080p - RGBA32", 3840, 2160, 1920, 1080, 4, 4, QImage::Format_RGBA8888);
	benchmarkResize("720p to 4K - Grayscale8", 1280, 720, 3840, 2160, 1, 1, QImage::Format_Grayscale8);
	benchmarkResize("720p to 4K - RGB24", 1280, 720, 3840, 2160, 3, 3, QImage::Format_RGB888);
}

// Controls: QImage::scaled with Qt::FastTransformation. Straight RGBA32 takes Qt's generic pipeline, RGB32 its dedicated loop.
TEST_CASE("Nearest-neighbor scaling", "[!benchmark][resize]")
{
	constexpr auto nearestNeighbor = ImageProcessing::ResizeKernel::NearestNeighbor;
	benchmarkResize("1080p to 4K nearest neighbor - RGB32", 1920, 1080, 3840, 2160, 3, 4, QImage::Format_RGB32, nullptr, nearestNeighbor);
	benchmarkResize("1080p to 4K nearest neighbor - RGBA32", 1920, 1080, 3840, 2160, 4, 4, QImage::Format_RGBA8888, nullptr, nearestNeighbor);
	benchmarkResize("640x480 to 1080p nearest neighbor - RGB32", 640, 480, 1920, 1080, 3, 4, QImage::Format_RGB32, nullptr, nearestNeighbor);
	benchmarkResize("640x480 to 1080p nearest neighbor - RGBA32", 640, 480, 1920, 1080, 4, 4, QImage::Format_RGBA8888, nullptr, nearestNeighbor);
	benchmarkResize("4K to 200 px wide nearest neighbor - RGB32", 3840, 2160, 200, 113, 3, 4, QImage::Format_RGB32, nullptr, nearestNeighbor);
	benchmarkResize("4K to 200 px wide nearest neighbor - RGBA32", 3840, 2160, 200, 113, 4, 4, QImage::Format_RGBA8888, nullptr, nearestNeighbor);
}

// The downscaling end of the cost model: hundreds of filter taps per output pixel
TEST_CASE("Extreme scale factors", "[!benchmark][resize]")
{
	benchmarkResize("4K image to 64x64 - RGB32", 3840, 2160, 64, 64, 3, 4, QImage::Format_RGB32);
}

// Separate from the common scenarios because of the 404 MB source alone
TEST_CASE("Very large image downscale", "[!benchmark][resize]")
{
	benchmarkResize("101 MP photo to 720p - RGB32", 11608, 8708, 1280, 720, 3, 4, QImage::Format_RGB32);
}

TEST_CASE("Parallel resize", "[!benchmark][resize][threading]")
{
	// Under a one-processor affinity mask the bands take turns on that processor: no parallel work to time
	if (CpuCount::get().logicalProcessorCount() == 1)
	{
		WARN("Parallel resize benchmarks skipped: the process may run on one logical processor only");
		return;
	}

	// IMAGE_PROCESSING_BENCHMARK_THREADS: the executors, the calling thread included; one per logical processor by default
	const int requestedExecutors = qEnvironmentVariableIntValue("IMAGE_PROCESSING_BENCHMARK_THREADS");
	const unsigned executors = requestedExecutors >= 2 ? static_cast<unsigned>(requestedExecutors) : std::max(std::thread::hardware_concurrency(), 2u);
	CThreadPool pool(executors - 1, "Resize benchmark pool");
	pool.waitUntilStarted();
	// The scenario names carry no thread count, to keep them comparable across machines
	std::cout << "Parallel resize benchmarks: " << pool.maxWorkersCount() + 1 << " executors\n";

	benchmarkResize("24 MP photo to 1080p viewport - RGB32", 6000, 4000, 1620, 1080, 3, 4, QImage::Format_RGB32, &pool);
	benchmarkResize("4K to 1080p - RGBA32", 3840, 2160, 1920, 1080, 4, 4, QImage::Format_RGBA8888, &pool);
	benchmarkResize("4K to 1080p - RGB24", 3840, 2160, 1920, 1080, 3, 3, QImage::Format_RGB888, &pool);
	benchmarkResize("720p image to 4K - RGBA32", 1280, 720, 3840, 2160, 4, 4, QImage::Format_RGBA8888, &pool);
	benchmarkResize("720p to 4K - RGB24", 1280, 720, 3840, 2160, 3, 3, QImage::Format_RGB888, &pool);
	benchmarkResize("1080p to 240p thumbnail - RGB32", 1920, 1080, 426, 240, 3, 4, QImage::Format_RGB32, &pool);
	benchmarkResize("4K image to 64x64 - RGB32", 3840, 2160, 64, 64, 3, 4, QImage::Format_RGB32, &pool);
	benchmarkResize("101 MP photo to 720p - RGB32", 11608, 8708, 1280, 720, 3, 4, QImage::Format_RGB32, &pool);
	benchmarkResize("1080p to 4K nearest neighbor - RGB32", 1920, 1080, 3840, 2160, 3, 4, QImage::Format_RGB32, &pool, ImageProcessing::ResizeKernel::NearestNeighbor);
	benchmarkResize("1080p to 4K nearest neighbor - RGBA32", 1920, 1080, 3840, 2160, 4, 4, QImage::Format_RGBA8888, &pool, ImageProcessing::ResizeKernel::NearestNeighbor);
	benchmarkResize("4K to 200 px wide - RGB32", 3840, 2160, 200, 113, 3, 4, QImage::Format_RGB32, &pool);
	benchmarkResize("4K to 200 px wide - RGBA32", 3840, 2160, 200, 113, 4, 4, QImage::Format_RGBA8888, &pool);
	benchmarkResize("4K to 200 px wide nearest neighbor - RGB32", 3840, 2160, 200, 113, 3, 4, QImage::Format_RGB32, &pool, ImageProcessing::ResizeKernel::NearestNeighbor);
	benchmarkResize("4K to 200 px wide nearest neighbor - RGBA32", 3840, 2160, 200, 113, 4, 4, QImage::Format_RGBA8888, &pool, ImageProcessing::ResizeKernel::NearestNeighbor);
}
