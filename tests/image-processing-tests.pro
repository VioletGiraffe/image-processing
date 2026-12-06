TEMPLATE = app
TARGET = image-processing-tests

CONFIG += console testcase strict_c++ c++2b
CONFIG -= c++17 c++2a

CONFIG(release, debug|release):CONFIG += optimize_full

QT += gui

CONFIG(debug, debug|release) {
	OUTPUT_DIR=debug
	DEFINES += _DEBUG
} else {
	OUTPUT_DIR=release
	DEFINES += NDEBUG=1
}

DESTDIR = $$PWD/bin/$${OUTPUT_DIR}
OBJECTS_DIR = $$PWD/build/$${OUTPUT_DIR}

# The commit the benchmark report names: IMAGE_PROCESSING_COMMIT where the tree has no git history, such as build_revisions.py's trees
BUILD_COMMIT = $$(IMAGE_PROCESSING_COMMIT)
isEmpty(BUILD_COMMIT) {
	BUILD_COMMIT = $$system(git -C $$shell_quote($$PWD) rev-parse --short HEAD 2>$$QMAKE_SYSTEM_NULL_DEVICE)
	UNCOMMITTED_CHANGES = $$system(git -C $$shell_quote($$PWD) status --porcelain --untracked-files=no 2>$$QMAKE_SYSTEM_NULL_DEVICE)
	!isEmpty(BUILD_COMMIT):!isEmpty(UNCOMMITTED_CHANGES):BUILD_COMMIT = "$${BUILD_COMMIT}, with uncommitted changes"
}
isEmpty(BUILD_COMMIT):BUILD_COMMIT = unknown
# write_file leaves an unchanged file untouched: the includer recompiles only when the text changes
BUILD_COMMIT_HEADER = "$${LITERAL_HASH}define IMAGE_PROCESSING_BUILD_COMMIT \"$${BUILD_COMMIT}\""
write_file($$PWD/build/build_commit.h, BUILD_COMMIT_HEADER)

win* {
	QMAKE_CXXFLAGS += /MP /Zi /FS /std:c++latest /permissive- /Zc:__cplusplus /utf-8
	QMAKE_CXXFLAGS_WARN_ON = /W4
	DEFINES += WIN32_LEAN_AND_MEAN NOMINMAX

	QMAKE_LFLAGS += /DEBUG
	# /OPT:REF and /OPT:ICF default to on only while /DEBUG is absent, so they must be restated alongside it.
	CONFIG(release, debug|release):QMAKE_LFLAGS += /OPT:REF /OPT:ICF
}

linux* | mac* | freebsd {
	*-g++*:QMAKE_CXXFLAGS_WARN_ON += -Wno-maybe-uninitialized # False positives on std::optional and std::expected
}

macx {
	# Qt 6.9 headers use ARM ACLE intrinsics without including arm_acle.h
	contains(QMAKE_HOST.arch, arm64)|contains(QMAKE_APPLE_DEVICE_ARCHS, arm64) {
		QMAKE_CXXFLAGS += -include arm_acle.h
	}
}

INCLUDEPATH += \
	$$PWD/.. \
	$$PWD/../../cpputils \
	$$PWD/../../cpp-template-utils \
	$$PWD/../../qtutils # Header-only use: catch_qt.hpp

SOURCES += \
	main.cpp \
	cimageresizer_benchmarks.cpp \
	cimageresizer_tests.cpp \
	qimage_resize_tests.cpp \
	$${PWD}/../../cpputils/threading/cthreadpool.cpp \
	$${PWD}/../../cpputils/threading/thread_helpers.cpp \
	$${PWD}/../../cpputils/assert/advanced_assert.cpp

# Carries the resizer's sources, headers, and the per-file /arch:AVX2 rule its SIMD kernels need
include(../resize/resize.pri)
