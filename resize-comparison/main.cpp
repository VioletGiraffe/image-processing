#include "cmainwindow.h"
#include "system/memoryinfo.hpp"

DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QImageReader>
#include <QtEnvironmentVariables>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>

int main(int argc, char* argv[])
{
	// Keeps QImage::scaled single-threaded, as in the benchmarks' controls; Qt reads it once, on the first use of its GUI thread pool
	qputenv("QT_NO_GUI_THREADPOOL", "1");

	QApplication app{ argc, argv };
	QApplication::setOrganizationName(QStringLiteral("VioletGiraffe"));
	QApplication::setApplicationName(QStringLiteral("Resize comparison"));
	// Qt's decode cap of 256 MiB rejects 32-bit images over 67 MP: 8 GiB instead, but no more than half the RAM and no less than 1 GiB
	const uint64_t halfRamMib = (physicalMemoryBytes() / 2) >> 20;
	QImageReader::setAllocationLimit(static_cast<int>(std::min<uint64_t>(8192, std::max<uint64_t>(1024, halfRamMib))));

	CMainWindow window;
	window.show();

	return QApplication::exec();
}
