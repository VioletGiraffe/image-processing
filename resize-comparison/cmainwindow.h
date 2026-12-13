#pragma once

#include "comparisonengine.h"
#include "threading/cthreadpool.h"

DISABLE_COMPILER_WARNINGS
#include <QMainWindow>
RESTORE_COMPILER_WARNINGS

class CPixelViewerWidget;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QSlider;
class QSpinBox;
class QTabWidget;
class QTableWidget;

class QDragEnterEvent;
class QDropEvent;
class QKeyEvent;

class CMainWindow final : public QMainWindow
{
	Q_OBJECT

public:
	CMainWindow();

protected:
	void dragEnterEvent(QDragEnterEvent* e) override;
	void dropEvent(QDropEvent* e) override;
	void keyReleaseEvent(QKeyEvent* e) override;
	void changeEvent(QEvent* e) override;

private:
	void openImage();
	void loadImageFile(const QString& path);
	void selectPattern(int patternIndex);
	void setSource(QImage image, const QString& name);
	void runComparison();

	void rebuildFlickerButtons();
	void setFlickerBaseline(size_t index);
	void showFlickerResult(size_t index);
	void releaseHeldFlickerKey();
	void updateGridPage();
	void rebuildDiffCombos();
	void updateDiffPage();
	void updateMetricsTable();

	[[nodiscard]] std::vector<CPixelViewerWidget*> allViewers() const;
	void connectViewerSync(CPixelViewerWidget* viewer);

private:
	CThreadPool _threadPool;

	QImage _source; // canonical format
	QString _sourceName;
	ComparisonOutput _comparison;
	size_t _flickerBaseline = 0; // the checked button: shown whenever no digit key is held
	int _heldFlickerKey = 0; // Qt::Key of the digit held down, 0 if none

	QComboBox* _patternCombo = nullptr;
	QSpinBox* _patternSizeSpin = nullptr;
	QDoubleSpinBox* _scaleSpin = nullptr;
	QCheckBox* _roundTripCheckBox = nullptr;
	QCheckBox* _threadPoolCheckBox = nullptr;
	QSpinBox* _timingRunsSpin = nullptr;

	QTabWidget* _tabs = nullptr;
	QWidget* _flickerPage = nullptr;
	QHBoxLayout* _flickerButtonRow = nullptr;
	QButtonGroup* _flickerButtons = nullptr;
	CPixelViewerWidget* _flickerViewer = nullptr;
	QGridLayout* _gridLayout = nullptr;
	std::vector<CPixelViewerWidget*> _gridViewers;
	QComboBox* _diffACombo = nullptr;
	QComboBox* _diffBCombo = nullptr;
	QSlider* _diffGainSlider = nullptr;
	QLabel* _diffGainLabel = nullptr;
	CPixelViewerWidget* _diffViewer = nullptr;

	QTableWidget* _metricsTable = nullptr;
	QLabel* _statusLabel = nullptr;
};
