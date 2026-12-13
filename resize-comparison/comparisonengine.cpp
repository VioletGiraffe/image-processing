#include "comparisonengine.h"
#include "imagemetrics.h"
#include "qimageviewutils.h"

#include "threading/cthreadpool.h"

DISABLE_COMPILER_WARNINGS
#include <QElapsedTimer>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <assert.h>
#include <functional>
#include <iterator>
#include <utility>

namespace
{
	using ImageProcessing::ResizeKernel;

	[[nodiscard]] QImage resizeWithOurs(const QImage& src, QSize target, const ImageProcessing::ParallelForFn& parallelFor, ResizeKernel kernel)
	{
		QImage dst{ target, src.format() };
		const auto srcView = constView(src);
		auto dstView = mutableView(dst);
		ImageProcessing::resize(dstView, srcView, {}, parallelFor, kernel);
		return dst;
	}
}

ComparisonOutput runComparison(const ComparisonInput& input)
{
	assert(input.timingRuns >= 2); // timingRuns + 1 runs, of which the two slowest are discarded

	ImageProcessing::ParallelForFn parallelFor;
	if (input.threadPool)
		parallelFor = [pool = input.threadPool](size_t count, const std::function<void(size_t)>& body) { pool->parallelFor(count, body); };

	ComparisonOutput output;
	QSize outputSize;
	if (input.roundTrip)
	{
		output.groundTruth = input.source;
		output.effectiveSource = resizeWithOurs(input.source, input.targetSize, parallelFor, ResizeKernel::Lanczos3);
		outputSize = input.source.size();
	}
	else
	{
		output.effectiveSource = input.source;
		outputSize = input.targetSize;
	}

	const QImage& src = output.effectiveSource;

	struct Implementation
	{
		QString name;
		QString shortName;
		std::function<QImage()> run;
	};

	const Implementation implementations[] = {
		{ QStringLiteral("Ours: auto"), QStringLiteral("Auto"), [&] { return resizeWithOurs(src, outputSize, parallelFor, ResizeKernel::Auto); } },
		{ QStringLiteral("Ours: Catmull-Rom"), QStringLiteral("Catmull-Rom"), [&] { return resizeWithOurs(src, outputSize, parallelFor, ResizeKernel::CatmullRom); } },
		{ QStringLiteral("Ours: Lanczos3"), QStringLiteral("Lanczos3"), [&] { return resizeWithOurs(src, outputSize, parallelFor, ResizeKernel::Lanczos3); } },
		{ QStringLiteral("Ours: nearest neighbor"), QStringLiteral("Nearest"), [&] { return resizeWithOurs(src, outputSize, parallelFor, ResizeKernel::NearestNeighbor); } },
		{ QStringLiteral("Ours: area"), QStringLiteral("Area"), [&] { return resizeWithOurs(src, outputSize, parallelFor, ResizeKernel::Area); } },
		{ QStringLiteral("Qt smooth"), QStringLiteral("Qt smooth"), [&] { return src.scaled(outputSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation); } },
		{ QStringLiteral("Qt fast"), QStringLiteral("Qt fast"), [&] { return src.scaled(outputSize, Qt::IgnoreAspectRatio, Qt::FastTransformation); } },
	};

	for (const auto& implementation : implementations)
	{
		ImplementationResult result;
		result.name = implementation.name;
		result.shortName = implementation.shortName;
		result.image = implementation.run(); // Warm-up run, and the displayed result
		output.results.push_back(std::move(result));
	}

	// Each round times every implementation once: a speed drift over time spreads over all of them, not the first one measured.
	// Every run produces a fresh image, so Qt's internal allocation and ours are timed alike.
	std::vector<std::vector<double>> runTimesMs(std::size(implementations));
	for (int round = 0; round < input.timingRuns + 1; ++round)
	{
		for (size_t i = 0; i < std::size(implementations); ++i)
		{
			QElapsedTimer timer;
			timer.start();
			[[maybe_unused]] const QImage timedResult = implementations[i].run();
			runTimesMs[i].push_back(static_cast<double>(timer.nsecsElapsed()) * 1e-6);
		}
	}

	for (size_t i = 0; i < output.results.size(); ++i)
	{
		ImplementationResult& result = output.results[i];
		std::vector<double>& times = runTimesMs[i];
		std::sort(times.begin(), times.end());
		times.resize(times.size() - 2); // The two slowest runs
		result.medianMs = times[times.size() / 2];

		if (output.hasMetrics())
		{
			result.psnrDb = ImageMetrics::psnrDb(result.image, output.groundTruth);
			result.ssim = ImageMetrics::meanSsim(result.image, output.groundTruth);
		}
	}

	return output;
}
