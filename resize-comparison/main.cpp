#include "cmainwindow.h"

DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QtEnvironmentVariables>
RESTORE_COMPILER_WARNINGS

int main(int argc, char* argv[])
{
	// Keeps QImage::scaled single-threaded, as in the benchmarks' controls; Qt reads it once, on the first use of its GUI thread pool
	qputenv("QT_NO_GUI_THREADPOOL", "1");

	QApplication app{ argc, argv };
	QApplication::setOrganizationName(QStringLiteral("VioletGiraffe"));
	QApplication::setApplicationName(QStringLiteral("Resize comparison"));

	CMainWindow window;
	window.show();

	return QApplication::exec();
}
