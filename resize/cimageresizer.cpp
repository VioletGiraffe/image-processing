#include "resize_internal.h"
#include "cpu_cache.h"

#include "compiler/compiler_warnings_control.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <numbers>
#include <numeric>
#include <optional>
#include <string.h>
#include <vector>

#if IMAGE_PROCESSING_X64 && defined(_MSC_VER)
	#include <intrin.h>
#endif

// The float equality tests are exact-zero checks by design
DISABLE_CLANG_GCC_WARNING("-Wfloat-equal")

using namespace ImageProcessing;
using namespace ImageProcessing::Detail;

namespace
{
#if IMAGE_PROCESSING_X64
	struct X64Features
	{
		bool sse41 = false;
		bool avx = false; // With the OS saving the YMM state
		bool avx2Fma = false;
		bool amd = false;
	};

	// Detected here, in a file compiled for the baseline instruction set: a kernel file's copy could hold instructions the CPU lacks
	[[nodiscard]] const X64Features& x64Features() noexcept
	{
		static const X64Features features = []() noexcept {
			X64Features detected;
#if defined(_MSC_VER)
			int registers[4];
			__cpuid(registers, 0);
			const int highestLeaf = registers[0];
			// The vendor string is in EBX, EDX, ECX
			char vendor[12];
			memcpy(vendor, &registers[1], 4);
			memcpy(vendor + 4, &registers[3], 4);
			memcpy(vendor + 8, &registers[2], 4);
			detected.amd = memcmp(vendor, "AuthenticAMD", 12) == 0;

			__cpuidex(registers, 1, 0);
			const int leaf1Ecx = registers[2];
			constexpr int fmaBit = 1 << 12;
			constexpr int sse41Bit = 1 << 19;
			constexpr int osXsaveBit = 1 << 27;
			constexpr int avxBit = 1 << 28;
			detected.sse41 = (leaf1Ecx & sse41Bit) != 0;
			// XCR0 bits 1 and 2: the OS saves the XMM and YMM state
			detected.avx = (leaf1Ecx & (osXsaveBit | avxBit)) == (osXsaveBit | avxBit) && (_xgetbv(0) & 0x6) == 0x6;
			if (detected.avx && (leaf1Ecx & fmaBit) != 0 && highestLeaf >= 7)
			{
				__cpuidex(registers, 7, 0);
				constexpr int avx2Bit = 1 << 5;
				detected.avx2Fma = (registers[1] & avx2Bit) != 0;
			}
#else
			detected.sse41 = __builtin_cpu_supports("sse4.1");
			detected.avx = __builtin_cpu_supports("avx");
			detected.avx2Fma = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
			detected.amd = __builtin_cpu_is("amd");
#endif
			return detected;
		}();

		return features;
	}
#endif

	// vzeroupper is usable: see resizeWithRingBudget for why it runs
	[[nodiscard]] bool hasUsableAvx() noexcept
	{
#if IMAGE_PROCESSING_X64
		return x64Features().avx;
#else
		return false;
#endif
	}

	// Runs worker(rowBegin, rowEnd) over [0, rowCount) split into contiguous bands: through the callback when the
	// total work justifies the dispatch overhead, serially otherwise (or with no callback). Blocks until done.
	template <class Worker>
	void forEachRowBand(const ParallelForFn& parallelFor, uint64_t rowCount, size_t elementsPerRow, Worker&& worker)
	{
		constexpr uint64_t minElementsPerBand = 32 * 1024;
		// The band count bounds the concurrency: the executors can never outnumber the bands
		constexpr uint64_t maxExecutors = 4;
		uint64_t bandCount = 1;
		if (parallelFor)
			bandCount = std::min({ rowCount, rowCount * elementsPerRow / minElementsPerBand, maxExecutors });

		if (bandCount <= 1)
		{
			worker(uint64_t{ 0 }, rowCount);
			return;
		}

		parallelFor(bandCount, [&](size_t band)
			{
				// Each thread has its own upper YMM state: resizeWithRingBudget cleared only the calling thread's
				if (hasUsableAvx())
					SimdSupport::clearAvxUpperState();

				worker(rowCount * band / bandCount, rowCount * (band + 1) / bandCount);
			});
	}

	// The tap tables are built in double and stored as float. A float source position loses its sub-pixel phase as
	// the destination coordinate grows - one ulp at 4K width is already 1.2e-4 - and the kernel slope turns that
	// straight into weight error. Cost is nil: this runs once per axis, not per pixel.
	[[nodiscard]] inline double sinc(double x) noexcept
	{
		if (x == 0.0)
			return 1.0;

		const double px = std::numbers::pi * x;
		return std::sin(px) / px;
	}

	struct BicubicKernel
	{
		static constexpr double radius = 2.0;

		[[nodiscard]] static inline double evaluate(double x) noexcept
		{
			x = std::abs(x);

			constexpr double a = -0.5; // Catmull-Rom
			if (x < 1.0)
				return ((a + 2.0) * x - (a + 3.0)) * x * x + 1.0;

			if (x < 2.0)
				return (((a * x - 5.0 * a) * x + 8.0 * a) * x - 4.0 * a);

			return 0.0;
		}
	};

	struct Lanczos3Kernel
	{
		static constexpr double radius = 3.0;

		[[nodiscard]] static inline double evaluate(double x) noexcept
		{
			x = std::abs(x);

			if (x == 0.0)
				return 1.0;

			if (x >= radius)
				return 0.0;

			return sinc(x) * sinc(x / radius);
		}
	};

	constexpr int64_t windowClamped = -1;

	// One dest coordinate's taps: foldedWeights[i] applies to source index first + i
	struct TapWindow
	{
		int64_t first;
		// The window's last source index, or windowClamped where border clamping folded weights into a boundary pixel: such weights repeat at no period
		int64_t last;
		// The source index taken where every weight is zero
		int64_t nearest;
	};

	// A kernel sampled at the source pixel centres, stretched by 1 / scale when downscaling
	template <class Kernel>
	class SampledTaps
	{
	public:
		SampledTaps(uint64_t srcSize, uint64_t dstSize) noexcept :
			_scale{ static_cast<double>(dstSize) / static_cast<double>(srcSize) },
			_downscale{ _scale < 1.0 },
			_support{ _downscale ? (Kernel::radius / _scale) : Kernel::radius },
			_srcMax{ static_cast<int64_t>(srcSize) - 1 }
		{
		}

		[[nodiscard]] size_t longestWindow() const noexcept
		{
			return static_cast<size_t>(2.0 * _support) + 2;
		}

		[[nodiscard]] TapWindow window(uint64_t d, std::vector<double>& foldedWeights) const
		{
			const double srcPos = (static_cast<double>(d) + 0.5) / _scale - 0.5;
			// The first source index nearer than support, where the kernels reach zero
			const int64_t left = static_cast<int64_t>(std::floor(srcPos - _support)) + 1;
			const int64_t right = static_cast<int64_t>(std::ceil(srcPos + _support));
			const int64_t runFirst = std::clamp(left, int64_t{ 0 }, _srcMax);
			const int64_t runLast = std::clamp(right, int64_t{ 0 }, _srcMax);

			// Border clamping repeats the boundary pixel, so out-of-range weights add into the boundary weight
			// exactly; folding them here (in double) is what keeps every run contiguous in the source.
			foldedWeights.assign(static_cast<size_t>(runLast - runFirst) + 1, 0.0);
			for (int64_t s = left; s <= right; ++s)
			{
				const double distance = srcPos - static_cast<double>(s);

				const double weight = _downscale
					? Kernel::evaluate(distance * _scale) * _scale
					: Kernel::evaluate(distance);

				foldedWeights[static_cast<size_t>(std::clamp(s, runFirst, runLast) - runFirst)] += weight;
			}

			return { runFirst, left >= 0 && right <= _srcMax ? right : windowClamped, static_cast<int64_t>(std::lround(srcPos)) };
		}

	private:
		double _scale;
		bool _downscale;
		double _support;
		int64_t _srcMax;
	};

	// A box filter: each source pixel weighted by how much of it the dest pixel covers. Downscales only.
	// In units of 1 / dstSize source pixels, source pixel s spans [s * dstSize, (s + 1) * dstSize) and dest pixel d spans
	// [d * srcSize, (d + 1) * srcSize): the overlaps are exact integers, so no weight is a rounding residue where two edges meet.
	class AreaTaps
	{
	public:
		AreaTaps(uint64_t srcSize, uint64_t dstSize) noexcept : _srcSize{ srcSize }, _dstSize{ dstSize }
		{
			// The products in window() fit 64 bits
			assert(dstSize < srcSize && srcSize <= UINT32_MAX);
		}

		[[nodiscard]] size_t longestWindow() const noexcept
		{
			return static_cast<size_t>(_srcSize / _dstSize) + 2;
		}

		[[nodiscard]] TapWindow window(uint64_t d, std::vector<double>& foldedWeights) const
		{
			const uint64_t coverBegin = d * _srcSize, coverEnd = coverBegin + _srcSize;
			const uint64_t first = coverBegin / _dstSize, last = (coverEnd - 1) / _dstSize;
			foldedWeights.resize(static_cast<size_t>(last - first) + 1);
			for (uint64_t s = first; s <= last; ++s)
				foldedWeights[static_cast<size_t>(s - first)] = static_cast<double>(std::min((s + 1) * _dstSize, coverEnd) - std::max(s * _dstSize, coverBegin));

			return { static_cast<int64_t>(first), static_cast<int64_t>(last), static_cast<int64_t>(nearestSourcePixel(d, _srcSize, _dstSize)) };
		}

	private:
		uint64_t _srcSize;
		uint64_t _dstSize;
	};

	// Nearest neighbor as one-tap runs: an axis that Area does not downscale, beside one that it does
	class NearestTaps
	{
	public:
		NearestTaps(uint64_t srcSize, uint64_t dstSize) noexcept : _srcSize{ srcSize }, _dstSize{ dstSize }
		{
		}

		[[nodiscard]] static constexpr size_t longestWindow() noexcept
		{
			return 1;
		}

		[[nodiscard]] TapWindow window(uint64_t d, std::vector<double>& foldedWeights) const
		{
			const auto nearest = static_cast<int64_t>(nearestSourcePixel(d, _srcSize, _dstSize));
			foldedWeights.assign(1, 1.0);
			return { nearest, nearest, nearest };
		}

	private:
		uint64_t _srcSize;
		uint64_t _dstSize;
	};

	// An axis under construction: the weights array still grows, so a run holds its weights by index
	struct IndexedTapRun
	{
		size_t firstSource;
		size_t firstWeight;
		size_t weightCount;
	};

	struct IndexedAxisWeights
	{
		AxisWeights::WeightVector weights;
		std::vector<IndexedTapRun> runs;
		size_t paddedRunLength = 0;
	};

	// The horizontal kernels load 8 weights where as few as 2 of the run remain: this slack keeps the last run's load in bounds
	constexpr size_t weightsSlack = 6;

	// runsStartInOrder: no run starts before an earlier one, at the price of zero weights kept at some runs' start
	template <class Taps>
	[[nodiscard]] inline IndexedAxisWeights buildAxisWeights(const Taps& taps, uint64_t srcSize, uint64_t dstSize, bool runsStartInOrder)
	{
		IndexedAxisWeights result;
		result.runs.reserve(dstSize);

		if (srcSize == 1) [[unlikely]]
		{
			result.weights.resize(1 + weightsSlack);
			result.weights[0] = 1.0f;
			result.runs.resize(dstSize, IndexedTapRun{ 0, 0, 1 });
			return result;
		}

		const int64_t srcMax = static_cast<int64_t>(srcSize) - 1;

		// Dest coordinates a period apart sample the source at the same sub-pixel phase, periodSourceStep pixels apart.
		// Their runs share one copy of the weights wherever border clamping touched neither: for an exact-ratio scale the
		// weights then stay in L1 through a row sweep.
		const uint64_t sizesGcd = std::gcd(srcSize, dstSize);
		const uint64_t period = dstSize / sizesGcd;
		const int64_t periodSourceStep = static_cast<int64_t>(srcSize / sizesGcd);
		// Per run: TapWindow::last
		std::vector<int64_t> windowEnds;
		windowEnds.reserve(dstSize);

		result.weights.reserve(std::min(dstSize, 2 * period) * (taps.longestWindow() + AxisWeights::runAlignment - 1));
		std::vector<double> foldedWeights;

		for (uint64_t d = 0; d < dstSize; ++d)
		{
			if (d >= period && windowEnds[d - period] != windowClamped && windowEnds[d - period] + periodSourceStep <= srcMax)
			{
				const IndexedTapRun& samePhaseRun = result.runs[d - period];
				result.runs.push_back(IndexedTapRun{ samePhaseRun.firstSource + static_cast<size_t>(periodSourceStep), samePhaseRun.firstWeight, samePhaseRun.weightCount });
				windowEnds.push_back(windowEnds[d - period] + periodSourceStep);
				continue;
			}

			const TapWindow window = taps.window(d, foldedWeights);
			windowEnds.push_back(window.last);

			// The window's last index lands where the kernels are exactly zero, so most runs carry a dead last tap: zeros at the end are dropped.
			// Zeros at the start, which a run at a whole-pixel phase has, are dropped unless the runs must start in order: such a run would start after the next one.
			// (Interior Lanczos zeros compute as ~1e-16, not 0.)
			size_t runEnd = foldedWeights.size();
			while (runEnd > 0 && foldedWeights[runEnd - 1] == 0.0)
				--runEnd;

			size_t runBegin = 0;
			if (!runsStartInOrder)
			{
				while (runBegin < runEnd && foldedWeights[runBegin] == 0.0)
					++runBegin;
			}

			// No nonzero weight: the whole window, for the nearest pixel below
			if (runEnd == 0) [[unlikely]]
				runEnd = foldedWeights.size();

			result.weights.resize((result.weights.size() + AxisWeights::runAlignment - 1) / AxisWeights::runAlignment * AxisWeights::runAlignment);
			const size_t firstWeight = result.weights.size();

			double sum = 0.0;
			for (size_t i = runBegin; i < runEnd; ++i)
			{
				result.weights.push_back(static_cast<float>(foldedWeights[i]));
				// Summing the stored floats rather than the doubles makes the normalization below cancel their
				// rounding, so a row of equal pixels still resolves to exactly that value.
				sum += static_cast<double>(result.weights.back());
			}

			if (sum != 0.0) [[likely]]
			{
				const double invSum = 1.0 / sum;
				for (size_t i = firstWeight; i < result.weights.size(); ++i)
					result.weights[i] = static_cast<float>(static_cast<double>(result.weights[i]) * invSum);
			}
			else
			{
				const int64_t trimmedFirst = window.first + static_cast<int64_t>(runBegin);
				const int64_t trimmedLast = window.first + static_cast<int64_t>(runEnd) - 1;
				std::fill(result.weights.begin() + static_cast<ptrdiff_t>(firstWeight), result.weights.end(), 0.0f);
				const int64_t nearest = std::clamp(window.nearest, trimmedFirst, trimmedLast);
				result.weights[firstWeight + static_cast<size_t>(nearest - trimmedFirst)] = 1.0f;
			}

			result.runs.push_back(IndexedTapRun{ static_cast<size_t>(window.first) + runBegin, firstWeight, runEnd - runBegin });
		}

		result.weights.resize(result.weights.size() + weightsSlack);

		return result;
	}

	// Where no run exceeds longestPaddedRun taps, pads every run to the longest, shortestPaddedXRun at least, with zero weights:
	// after the run, or before it where it would pass the source's end. Does nothing to a source narrower than that.
	inline void padRunsToOneLength(IndexedAxisWeights& axis, size_t srcSize, size_t longestPaddedRun)
	{
		size_t paddedCount = shortestPaddedXRun;
		for (const IndexedTapRun& run : axis.runs)
			paddedCount = std::max(paddedCount, run.weightCount);

		if (srcSize < paddedCount || paddedCount > longestPaddedRun)
			return;

		// Whole blocks of the 8 weights the horizontal kernels load
		const size_t storedCount = (paddedCount + AxisWeights::runAlignment - 1) / AxisWeights::runAlignment * AxisWeights::runAlignment;
		static_assert(AxisWeights::runAlignment >= 8);
		AxisWeights::WeightVector paddedWeights;
		paddedWeights.reserve(axis.weights.size());
		// Runs that shared their weights still do: indexed by a run's old first weight, for runs with no leading zeros
		constexpr size_t notPlaced = SIZE_MAX;
		std::vector<size_t> paddedFirstWeight(axis.weights.size(), notPlaced);

		for (IndexedTapRun& run : axis.runs)
		{
			const size_t runEnd = run.firstSource + paddedCount;
			const size_t leadingZeros = runEnd > srcSize ? runEnd - srcSize : 0;
			size_t firstWeight = leadingZeros == 0 ? paddedFirstWeight[run.firstWeight] : notPlaced;
			if (firstWeight == notPlaced)
			{
				firstWeight = paddedWeights.size();
				const auto runWeights = axis.weights.begin() + static_cast<ptrdiff_t>(run.firstWeight);
				paddedWeights.insert(paddedWeights.end(), leadingZeros, 0.0f);
				paddedWeights.insert(paddedWeights.end(), runWeights, runWeights + static_cast<ptrdiff_t>(run.weightCount));
				paddedWeights.insert(paddedWeights.end(), storedCount - run.weightCount - leadingZeros, 0.0f);
				if (leadingZeros == 0)
					paddedFirstWeight[run.firstWeight] = firstWeight;
			}

			run = IndexedTapRun{ run.firstSource - leadingZeros, firstWeight, paddedCount };
		}

		paddedWeights.resize(paddedWeights.size() + weightsSlack);
		axis.weights = std::move(paddedWeights);
		axis.paddedRunLength = paddedCount;
	}

	[[nodiscard]] inline AxisWeights withRunAddresses(IndexedAxisWeights&& indexed)
	{
		AxisWeights result;
		result.weights = std::move(indexed.weights);
		result.paddedRunLength = indexed.paddedRunLength;
		result.runs.reserve(indexed.runs.size());
		for (const IndexedTapRun& run : indexed.runs)
			result.runs.push_back(TapRun{ run.firstSource, result.weights.data() + run.firstWeight, run.weightCount });

		return result;
	}

	// Fills axis.runTriples from x runs padded to 4 taps, for a level that filters them three at a time.
	// Leaves them empty where a triple's starts step other than 0 or 1 pixel, or a start passes 32 bits: the runs are then filtered one at a time.
	inline void buildRunTriples(AxisWeights& axis)
	{
		assert(axis.paddedRunLength == 4 && axis.runTriples.empty());
		// A triple's 12 weights in a cache line of their own
		constexpr size_t tripleWeightStride = 16;

		const size_t tripleCount = axis.runs.size() / 3;
		std::vector<TapRunTriple> triples(tripleCount);
		// Each triple's weights as an offset: weights reallocates while it grows
		std::vector<size_t> weightOffsets(tripleCount);
		AxisWeights::WeightVector weights;
		std::map<std::array<const float*, 3>, size_t> placedWeights;
		for (size_t triple = 0; triple < tripleCount; ++triple)
		{
			const TapRun* const runs = axis.runs.data() + triple * 3;
			// The x runs start in order: no step is negative
			const size_t step1 = runs[1].firstSource - runs[0].firstSource, step2 = runs[2].firstSource - runs[1].firstSource;
			if (step1 > 1 || step2 > 1 || runs[0].firstSource > UINT32_MAX)
				return;

			const std::array<const float*, 3> runWeights{ runs[0].weights, runs[1].weights, runs[2].weights };
			const auto [placed, newWeights] = placedWeights.try_emplace(runWeights, weights.size());
			if (newWeights)
			{
				for (const float* const runWeight : runWeights)
					weights.insert(weights.end(), runWeight, runWeight + 4);
				weights.resize(weights.size() + tripleWeightStride - 12);
			}

			triples[triple] = { static_cast<uint32_t>(runs[0].firstSource), static_cast<uint32_t>(step1 + 2 * step2), nullptr };
			weightOffsets[triple] = placed->second;
		}

		axis.tripleWeights = std::move(weights);
		for (size_t triple = 0; triple < tripleCount; ++triple)
			triples[triple].weights = axis.tripleWeights.data() + weightOffsets[triple];
		axis.runTriples = std::move(triples);
	}

	[[nodiscard]] inline IndexedAxisWeights buildAxisWeightsForKernel(ResizeKernel kernel, uint64_t srcSize, uint64_t dstSize, bool runsStartInOrder)
	{
		if (kernel == ResizeKernel::Auto)
			kernel = dstSize >= srcSize ? ResizeKernel::CatmullRom : ResizeKernel::Lanczos3;
		else if (kernel == ResizeKernel::Area && dstSize >= srcSize)
			kernel = ResizeKernel::NearestNeighbor;

		switch (kernel)
		{
		case ResizeKernel::Lanczos3: return buildAxisWeights(SampledTaps<Lanczos3Kernel>{ srcSize, dstSize }, srcSize, dstSize, runsStartInOrder);
		case ResizeKernel::Area: return buildAxisWeights(AreaTaps{ srcSize, dstSize }, srcSize, dstSize, runsStartInOrder);
		case ResizeKernel::NearestNeighbor: return buildAxisWeights(NearestTaps{ srcSize, dstSize }, srcSize, dstSize, runsStartInOrder);
		default:
			assert(kernel == ResizeKernel::CatmullRom);
			return buildAxisWeights(SampledTaps<BicubicKernel>{ srcSize, dstSize }, srcSize, dstSize, runsStartInOrder);
		}
	}

	using PixelPremultiplier = void(uint8_t* dest, const uint8_t* source, size_t pixelCount) noexcept;

	template <size_t Channels>
	[[nodiscard]] PixelPremultiplier* pixelPremultiplierFor([[maybe_unused]] SimdLevel simdLevel) noexcept
	{
#if IMAGE_PROCESSING_X64
		switch (simdLevel)
		{
		case SimdLevel::Avx2: return &Avx2::premultiplyPixels<Channels>;
		case SimdLevel::Avx: return &Avx::premultiplyPixels<Channels>;
		default: return &Sse41::premultiplyPixels<Channels>;
		}
#else
		return &Neon::premultiplyPixels<Channels>;
#endif
	}

	// premultiplyPixelsScalar from source to dest, through the SIMD level's code for tightly packed 2 and 4 channels; dest may be source
	void premultiplyPixels(uint8_t* dest, const uint8_t* source, size_t pixelCount, size_t pixelStride, size_t channels, SimdLevel simdLevel) noexcept
	{
		if (pixelStride == channels && channels == 4)
		{
			pixelPremultiplierFor<4>(simdLevel)(dest, source, pixelCount);
			return;
		}

		if (pixelStride == channels && channels == 2)
		{
			pixelPremultiplierFor<2>(simdLevel)(dest, source, pixelCount);
			return;
		}

		if (dest != source)
			::memcpy(dest, source, pixelCount * pixelStride);

		premultiplyPixelsScalar(dest, pixelCount, pixelStride, channels);
	}

	inline void copyUnscaledCrop(ImageView<false>& dest, const ImageView<true>& source, Rect srcRect, size_t pixelStride, SimdLevel simdLevel)
	{
		const bool premultiplyAlpha = hasStraightAlpha(source);
		const size_t logicalRowBytes = static_cast<size_t>(dest.width) * pixelStride;
		for (uint64_t y = 0; y < dest.height; ++y)
		{
			const auto* srcRow = source.scanLine<uint8_t>(srcRect.top + y) + srcRect.left * pixelStride;
			auto* dstRow = dest.scanLine<uint8_t>(y);
			if (premultiplyAlpha)
				premultiplyPixels(dstRow, srcRow, static_cast<size_t>(dest.width), pixelStride, source.channels, simdLevel);
			else
				::memcpy(dstRow, srcRow, logicalRowBytes);
		}
	}

	using FourBytePixelExpander = void(uint8_t* destRow, const uint8_t* sourceSpan, const FourBytePixelExpansion& plan) noexcept;

	// Fills plan for the level's expander; null where the plan comes out empty
	[[nodiscard]] FourBytePixelExpander* planFourBytePixelExpansion(FourBytePixelExpansion& plan, uint64_t srcWidth, uint64_t destWidth, [[maybe_unused]] SimdLevel simdLevel)
	{
		FourBytePixelExpander* expander = nullptr;
#if IMAGE_PROCESSING_X64
		switch (simdLevel)
		{
		case SimdLevel::Avx2:
			Avx2::planFourBytePixelExpansion(plan, srcWidth, destWidth);
			expander = &Avx2::expandFourBytePixels;
			break;
		case SimdLevel::Avx:
			Avx::planFourBytePixelExpansion(plan, srcWidth, destWidth);
			expander = &Avx::expandFourBytePixels;
			break;
		default:
			Sse41::planFourBytePixelExpansion(plan, srcWidth, destWidth);
			expander = &Sse41::expandFourBytePixels;
			break;
		}
#else
		Neon::planFourBytePixelExpansion(plan, srcWidth, destWidth);
		expander = &Neon::expandFourBytePixels;
#endif
		return plan.sourceOffsets.empty() ? nullptr : expander;
	}

	// PixelStride 0: the stride is read from the views at run time
	template <size_t PixelStride>
	void resizeNearestNeighbor(ImageView<false>& dest, const ImageView<true>& source, Rect srcRect, const ParallelForFn& parallelFor, SimdLevel simdLevel)
	{
		const size_t pixelStride = PixelStride != 0 ? PixelStride : source.pixelStrideBytes;
		assert(pixelStride == source.pixelStrideBytes);

		// Four-byte pixels expand in SIMD blocks where the level has a plan; the scalar copy serves the rest
		FourBytePixelExpansion expansion;
		FourBytePixelExpander* expandFourBytePixels = nullptr;
		if constexpr (PixelStride == 4)
			expandFourBytePixels = planFourBytePixelExpansion(expansion, srcRect.w, dest.width, simdLevel);

		const size_t destWidth = static_cast<size_t>(dest.width);
		std::vector<size_t> sourceOffsets(expandFourBytePixels ? 0 : destWidth);
		for (size_t dx = 0; dx < sourceOffsets.size(); ++dx)
			sourceOffsets[dx] = static_cast<size_t>(nearestSourcePixel(dx, srcRect.w, dest.width)) * pixelStride;

		const size_t destRowBytes = destWidth * pixelStride;
		const size_t sourceSpanPixels = static_cast<size_t>(srcRect.w);
		const bool premultiplyAlpha = hasStraightAlpha(source);
		// Premultiplies the narrower of the two: the source span when upscaling, the dest row when downscaling
		const bool premultiplySourceSpan = premultiplyAlpha && srcRect.w <= dest.width;

		forEachRowBand(parallelFor, dest.height, destRowBytes, [&](uint64_t rowBegin, uint64_t rowEnd)
		{
			std::vector<uint8_t> premultipliedSpan(premultiplySourceSpan ? sourceSpanPixels * pixelStride : 0);
			uint64_t previousSourceRow = UINT64_MAX;
			for (uint64_t dy = rowBegin; dy < rowEnd; ++dy)
			{
				uint8_t* destRow = dest.scanLine<uint8_t>(dy);
				const uint64_t sourceRow = nearestSourcePixel(dy, srcRect.h, dest.height);
				if (sourceRow == previousSourceRow)
				{
					::memcpy(destRow, dest.scanLine<uint8_t>(dy - 1), destRowBytes);
					continue;
				}
				previousSourceRow = sourceRow;

				const uint8_t* sourceSpan = source.scanLine<uint8_t>(srcRect.top + sourceRow) + srcRect.left * pixelStride;
				if (premultiplySourceSpan)
				{
					premultiplyPixels(premultipliedSpan.data(), sourceSpan, sourceSpanPixels, pixelStride, source.channels, simdLevel);
					sourceSpan = premultipliedSpan.data();
				}

				if (expandFourBytePixels)
					expandFourBytePixels(destRow, sourceSpan, expansion);
				else
				{
					for (size_t dx = 0; dx < destWidth; ++dx)
						::memcpy(destRow + dx * pixelStride, sourceSpan + sourceOffsets[dx], pixelStride);
				}

				if (premultiplyAlpha && !premultiplySourceSpan)
					premultiplyPixels(destRow, destRow, destWidth, pixelStride, source.channels, simdLevel);
			}
		});
	}

	// Dest columns per strip: each thread holds a ring of temp rows for one strip at a time, and the strip width bounds
	// that ring to ringBudgetBytes, so that it stays in a small L2 shared by all cores, such as the Pi 4's.
	[[nodiscard]] size_t stripWidthFor(uint64_t destWidth, const AxisWeights& yWeights, size_t channels, size_t ringBudgetBytes) noexcept
	{
		// The vertical pass writes whole blocks, with a pixel-by-pixel tail per strip
		const size_t widthGranule = verticalBlockPixels(channels);

		// Narrower strips cost more than a ring past the budget does
		constexpr size_t minStripWidth = 64;
		assert(widthGranule <= minStripWidth);

		const size_t width = static_cast<size_t>(destWidth);
		const size_t maxStripWidth = std::max(minStripWidth, ringBudgetBytes / (yWeights.longestRun() * channels * sizeof(float)));
		const size_t stripCount = (width + maxStripWidth - 1) / maxStripWidth;
		// Equal widths: a narrow last strip would pay the per-strip costs for little work
		const size_t equalWidth = (width + stripCount - 1) / stripCount;
		return std::min(width, (equalWidth + widthGranule - 1) / widthGranule * widthGranule);
	}

	// Faults in dest rows [rowBegin, rowEnd) in address order, writing one logical byte per page: the resize overwrites it.
	// Windows charges ~2.5x per demand-zero fault when column strips touch fresh pages out of order.
	void touchDestPagesInOrder(ImageView<false>& dest, uint64_t rowBegin, uint64_t rowEnd, size_t pixelStride) noexcept
	{
		constexpr size_t pageSize = 4096;
		const size_t logicalRowBytes = static_cast<size_t>(dest.width) * pixelStride;
		for (uint64_t y = rowBegin; y < rowEnd; ++y)
		{
			// Volatile: the store exists for its fault, and the resize's later store to the same byte would make it dead
			volatile uint8_t* const row = dest.scanLine<uint8_t>(y);
			for (size_t offset = 0; offset < logicalRowBytes; offset += pageSize)
				row[offset] = 0;

			row[logicalRowBytes - 1] = 0;
		}
	}

	using RowResizer = void(const ImageView<true>& source, Rect srcRect, ImageView<false>& dest, const AxisWeights& xWeights, const AxisWeights& yWeights,
		size_t stripWidth, uint64_t destRowBegin, uint64_t destRowEnd);

	template <size_t Channels, size_t PixelStride>
	[[nodiscard]] RowResizer* rowResizerFor([[maybe_unused]] SimdLevel simdLevel) noexcept
	{
#if IMAGE_PROCESSING_X64
		switch (simdLevel)
		{
		case SimdLevel::Avx2: return &Avx2::resizeRows<Channels, PixelStride>;
		case SimdLevel::Avx: return &Avx::resizeRows<Channels, PixelStride>;
		default: return &Sse41::resizeRows<Channels, PixelStride>;
		}
#else
		return &Neon::resizeRows<Channels, PixelStride>;
#endif
	}

	[[nodiscard]] size_t longestPaddedXRun([[maybe_unused]] SimdLevel simdLevel, size_t channels) noexcept
	{
#if IMAGE_PROCESSING_X64
		switch (simdLevel)
		{
		case SimdLevel::Avx2: return Avx2::longestPaddedXRun(channels);
		case SimdLevel::Avx: return Avx::longestPaddedXRun(channels);
		default: return Sse41::longestPaddedXRun(channels);
		}
#else
		return Neon::longestPaddedXRun(channels);
#endif
	}

	[[nodiscard]] bool filtersRunTriples([[maybe_unused]] SimdLevel simdLevel, size_t channels) noexcept
	{
#if IMAGE_PROCESSING_X64
		switch (simdLevel)
		{
		case SimdLevel::Avx2: return Avx2::filtersRunTriples(channels);
		case SimdLevel::Avx: return Avx::filtersRunTriples(channels);
		default: return Sse41::filtersRunTriples(channels);
		}
#else
		return Neon::filtersRunTriples(channels);
#endif
	}

	template <size_t Channels>
	void resizeImpl(ImageView<false>& dest, const ImageView<true>& source, Rect srcRect, const ParallelForFn& parallelFor, ResizeKernel kernel, SimdLevel simdLevel, size_t ringBudgetBytes)
	{
		static_assert(Channels >= 1 && Channels <= 4);

		assert(source.width > 0 && source.height > 0);
		assert(dest.width > 0 && dest.height > 0);

		assert(source.channels == Channels);
		assert(dest.channels == Channels);
		assert(source.bytesPerChannel == 1);
		assert(dest.bytesPerChannel == 1);
		assert(source.pixelStrideBytes == dest.pixelStrideBytes);
		assert(source.pixelStrideBytes >= Channels);

		const size_t pixelStride = source.pixelStrideBytes;

		if (srcRect.w == dest.width && srcRect.h == dest.height)
		{
			copyUnscaledCrop(dest, source, srcRect, pixelStride, simdLevel);
			return;
		}

		// Area with neither axis downscaled is nearest neighbor throughout
		if (kernel == ResizeKernel::Area && srcRect.w <= dest.width && srcRect.h <= dest.height)
			kernel = ResizeKernel::NearestNeighbor;

		if (kernel == ResizeKernel::NearestNeighbor)
		{
			// Tight packing and four-byte pixels get a compile-time stride: a pixel then copies as one load and one store
			if (pixelStride == Channels)
				resizeNearestNeighbor<Channels>(dest, source, srcRect, parallelFor, simdLevel);
			else if (pixelStride == 4)
				resizeNearestNeighbor<4>(dest, source, srcRect, parallelFor, simdLevel);
			else
				resizeNearestNeighbor<0>(dest, source, srcRect, parallelFor, simdLevel);
			return;
		}

		// The x runs in order: the horizontal passes and their source buffers take them so.
		// The y runs not: a kept zero is a tap where the vertical pass walks its window (NEON), on every third row of a 3x upscale.
		auto indexedXWeights = buildAxisWeightsForKernel(kernel, srcRect.w, dest.width, true);
		padRunsToOneLength(indexedXWeights, static_cast<size_t>(srcRect.w), longestPaddedXRun(simdLevel, Channels));
		AxisWeights xWeights = withRunAddresses(std::move(indexedXWeights));
		assert(std::ranges::is_sorted(xWeights.runs, {}, &TapRun::firstSource));
		if (xWeights.paddedRunLength == 4 && filtersRunTriples(simdLevel, Channels))
			buildRunTriples(xWeights);
		const AxisWeights yWeights = withRunAddresses(buildAxisWeightsForKernel(kernel, srcRect.h, dest.height, false));

		const size_t tempRowStride = static_cast<size_t>(dest.width) * Channels;
		// A dest row's work includes producing its share of temp rows, srcRect.h / dest.height of them
		const size_t elementsPerDestRow = tempRowStride + tempRowStride * static_cast<size_t>(srcRect.h) / static_cast<size_t>(dest.height);
		const size_t stripWidth = stripWidthFor(dest.width, yWeights, Channels, ringBudgetBytes);
		const bool touchDestPages = stripWidth < dest.width;

		// Tight packing and RGB32 get a compile-time stride: the kernels' vector conversion and writes need one
		RowResizer* resizeRows = rowResizerFor<Channels, 0>(simdLevel);
		if (pixelStride == Channels)
			resizeRows = rowResizerFor<Channels, Channels>(simdLevel);
		else if (Channels == 3 && pixelStride == 4)
			resizeRows = rowResizerFor<3, 4>(simdLevel);

		forEachRowBand(parallelFor, dest.height, elementsPerDestRow, [&](uint64_t rowBegin, uint64_t rowEnd)
		{
			if (touchDestPages)
				touchDestPagesInOrder(dest, rowBegin, rowEnd, pixelStride);

			resizeRows(source, srcRect, dest, xWeights, yWeights, stripWidth, rowBegin, rowEnd);
		});
	}
}

Detail::TempRowRing::TempRowRing(const AxisWeights& yWeights, uint64_t destRowBegin, uint64_t destRowEnd, size_t rowStride, size_t batchRows, size_t destRowsPerStep, size_t startOffset) :
	_rowStride{ rowStride }
{
	assert(destRowBegin < destRowEnd);
	assert(batchRows >= 1 && destRowsPerStep >= 1);

	// While writing a step's dest rows, production has passed the latest end of their windows by at most batchRows - 1 rows,
	// and end-trimming lets a later window start slightly before an earlier one - so each step's end is measured against the
	// earliest start any not-yet-written row still needs.
	uint64_t firstNeededRow = UINT64_MAX;
	size_t rowCount = 0;
	for (uint64_t dy = destRowEnd; dy-- > destRowBegin;)
	{
		firstNeededRow = std::min(firstNeededRow, static_cast<uint64_t>(yWeights.runFor(dy).firstSource));
		if ((dy - destRowBegin) % destRowsPerStep != 0)
			continue;

		size_t stepWindowEnd = 0;
		for (uint64_t stepRow = dy; stepRow < std::min(dy + destRowsPerStep, destRowEnd); ++stepRow)
		{
			const auto run = yWeights.runFor(stepRow);
			stepWindowEnd = std::max(stepWindowEnd, run.firstSource + run.weights.size());
		}
		rowCount = std::max(rowCount, stepWindowEnd + batchRows - 1 - static_cast<size_t>(firstNeededRow));
	}

	_firstNeededRow = firstNeededRow;
	_rowCount = rowCount;
	_rows = makeAlignedFloats(startOffset + rowCount * rowStride);
	_firstRow = _rows.get() + startOffset;
}

// Each thread's temp-row ring gets half of its L2 share: the source floats, weights and dest rows need the rest.
// An undetected L2 counts as the Pi 4's: 1 MB shared by four cores.
size_t Detail::detectedRingBudgetBytes()
{
	static const size_t budget = [] {
		const size_t l2Share = smallestL2BytesPerLogicalProcessor();
		return (l2Share != 0 ? l2Share : 1024 * 1024 / 4) / 2;
	}();
	return budget;
}

std::optional<SimdLevel> ImageProcessing::detectedSimdLevel() noexcept
{
#if IMAGE_PROCESSING_X64
	const X64Features& features = x64Features();
	if (features.avx2Fma)
		return SimdLevel::Avx2;
	// AMD's CPUs with AVX and no AVX2 split 256-bit operations in two: unmeasured, they keep SSE4.1
	if (features.avx && !features.amd)
		return SimdLevel::Avx;
	if (features.sse41)
		return SimdLevel::Sse41;
	return std::nullopt;
#else
	return SimdLevel::Neon;
#endif
}

void ImageProcessing::resize(ImageView<false>& dest, const ImageView<true>& source, Rect srcRect, const ParallelForFn& parallelFor, ResizeKernel kernel, std::optional<SimdLevel> simdCap)
{
	resizeWithRingBudget(dest, source, srcRect, parallelFor, kernel, simdCap, detectedRingBudgetBytes());
}

void Detail::resizeWithRingBudget(ImageView<false>& dest, const ImageView<true>& source, Rect srcRect, const ParallelForFn& parallelFor, ResizeKernel kernel, std::optional<SimdLevel> simdCap, size_t ringBudgetBytes)
{
	assert(ringBudgetBytes > 0);
	assert(source.width > 0 && source.height > 0);
	assert(dest.width > 0 && dest.height > 0);

	assert(source.channels == dest.channels);
	assert(source.bytesPerChannel == dest.bytesPerChannel);
	assert(source.pixelStrideBytes == dest.pixelStrideBytes);
	assert(!hasAlphaChannel(dest.channels) || dest.alphaKind == AlphaKind::Premultiplied);

	if (source.channels == 0 || source.channels > 4 || dest.channels > 4)
	{
		assert(false && "Only images with one to four channels are supported");
		return;
	}

	if (source.bytesPerChannel != 1)
	{
		assert(false && "Only one-byte image channels are supported");
		return;
	}

	const std::optional<SimdLevel> detectedLevel = detectedSimdLevel();
	if (!detectedLevel)
	{
		assert(false && "The CPU lacks SSE4.1, the resizer's minimum on x64");
		return;
	}

	// x64's levels are ordered, and ARM64 has one
	assert(!simdCap || ((*simdCap == SimdLevel::Neon) == IMAGE_PROCESSING_ARM64 && *simdCap <= *detectedLevel));
	const SimdLevel simdLevel = simdCap ? std::min(*simdCap, *detectedLevel) : *detectedLevel;

	if (srcRect.w == 0 || srcRect.h == 0)
		srcRect = Rect{ 0, 0, source.width, source.height };
	else
	{
		// Preserve the requested size where possible, shifting each axis independently to keep the rectangle inside the source.
		srcRect.w = std::min(srcRect.w, source.width);
		srcRect.h = std::min(srcRect.h, source.height);
		srcRect.left = std::min(srcRect.left, source.width - srcRect.w);
		srcRect.top = std::min(srcRect.top, source.height - srcRect.h);
	}

	// This file is compiled for the baseline instruction set, so its scalar float code - weight building above
	// all - is legacy-SSE encoded and stalls on every instruction while the upper YMM state is dirty, as a caller
	// that used 256-bit AVX without vzeroupper leaves it (~10% of a resize). The SSE4.1 kernels are legacy-SSE encoded too.
	// The check: vzeroupper needs AVX.
	if (hasUsableAvx())
		SimdSupport::clearAvxUpperState();

	switch (source.channels)
	{
	case 1: resizeImpl<1>(dest, source, srcRect, parallelFor, kernel, simdLevel, ringBudgetBytes); return;
	case 2: resizeImpl<2>(dest, source, srcRect, parallelFor, kernel, simdLevel, ringBudgetBytes); return;
	case 3: resizeImpl<3>(dest, source, srcRect, parallelFor, kernel, simdLevel, ringBudgetBytes); return;
	case 4: resizeImpl<4>(dest, source, srcRect, parallelFor, kernel, simdLevel, ringBudgetBytes); return;
	}
}
