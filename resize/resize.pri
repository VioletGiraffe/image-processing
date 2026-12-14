HEADERS += \
	$$PWD/cimageresizer.h \
	$$PWD/cpu_cache.h \
	$$PWD/qimage_resize.h \
	$$PWD/resize_internal.h \
	$$PWD/simd_primitives_avx.h \
	$$PWD/simd_primitives_avx2.h \
	$$PWD/simd_primitives_neon.h \
	$$PWD/simd_primitives_sse41.h \
	$$PWD/simd_support.h

# The SSE4.1 kernels need no compiler switch: MSVC compiles SSE4.1 intrinsics anywhere, GCC and Clang take the target attribute
SOURCES += \
	$$PWD/cimageresizer.cpp \
	$$PWD/cimageresizer_simd_neon.cpp \
	$$PWD/cimageresizer_simd_sse41.cpp \
	$$PWD/cpu_cache.cpp

# Each cimageresizer_simd_<level>.cpp compiles cimageresizer_simd.inl and area_resize.inl for its instruction set.
# Each compiles to nothing on other architectures, so none is listed conditionally: a macOS universal build compiles every TU for both.
OTHER_FILES += $$PWD/cimageresizer_simd.inl $$PWD/area_resize.inl

# Clang may fuse a multiply and an add across statements, as GCC does by default: Clang's default fuses within one expression only.
# Not clang-cl or MSVC: they keep their defaults.
contains(QMAKE_COMPILER, clang): QMAKE_CXXFLAGS += -ffp-contract=fast

# The AVX and AVX2 kernels need every intrinsic VEX-encoded, the 128-bit ones included: a legacy SSE encoding stalls for
# tens of cycles per instruction whenever the process left the upper YMM state dirty, which any AVX-using host
# does. GCC and Clang, clang-cl included, get that per function from the target attribute; MSVC only has the per-TU
# switch, so its kernels compile as separate objects. Flags are expanded here rather than taken from $(CXXFLAGS)
# because the VS project generator emits fully expanded command lines and has no makefile macros.
# The linker keeps one copy of each inline function, possibly an AVX or AVX2 object's: CI runs the tests on emulated CPUs
# without AVX and without AVX2 to catch it executing.
*msvc*:!contains(QMAKE_COMPILER, clang_cl) {
	KERNEL_CXXFLAGS = $$QMAKE_CXXFLAGS
	CONFIG(debug, debug|release): KERNEL_CXXFLAGS += $$QMAKE_CXXFLAGS_DEBUG
	else: KERNEL_CXXFLAGS += $$QMAKE_CXXFLAGS_RELEASE
	KERNEL_CXXFLAGS += $$QMAKE_CXXFLAGS_WARN_ON $$QMAKE_CXXFLAGS_EXCEPTIONS_ON $$QMAKE_CXXFLAGS_RTTI_ON
	# Feature files append to QMAKE_CXXFLAGS after this .pri is evaluated, so flags from there must be repeated
	KERNEL_CXXFLAGS += -utf-8
	for(kernelDefine, DEFINES): KERNEL_CXXFLAGS += -D$$kernelDefine
	for(kernelIncludePath, INCLUDEPATH): KERNEL_CXXFLAGS += -I$$shell_quote($$kernelIncludePath)
	# The generator supplies /Fd to its own compile rules but not to these, and /Zi without it writes the PDB to
	# the build's working directory, where the linker will not find it and drops the objects' symbols (LNK4099).
	KERNEL_CXXFLAGS += -Fd$$shell_quote($${OBJECTS_DIR}/)

	# /QIntel-jcc-erratum keeps jumps off 32-byte boundaries: without it the short upscale loops run 5-10% slower on Alder Lake at some code placements.
	# Not applied to the SSE4.1 kernels: it costs them 17-35% on Gracemont. Nor to the AVX ones: the CPUs that run them predate the erratum.
	avx2Compiler.commands = $$QMAKE_CXX -c $$KERNEL_CXXFLAGS /arch:AVX2 /QIntel-jcc-erratum ${QMAKE_FILE_IN} -Fo${QMAKE_FILE_OUT}
	avxCompiler.commands = $$QMAKE_CXX -c $$KERNEL_CXXFLAGS /arch:AVX ${QMAKE_FILE_IN} -Fo${QMAKE_FILE_OUT}
	# The VS project generator scans no includes for an extra compiler: only these reach the rules' inputs
	for(kernelLevel, $$list(avx2 avx)): $${kernelLevel}Compiler.depends = $$PWD/cimageresizer_simd.inl $$PWD/area_resize.inl $$PWD/simd_primitives_$${kernelLevel}.h $$PWD/simd_support.h $$PWD/resize_internal.h $$PWD/cimageresizer.h
} else:contains(QT_ARCH, x86_64) {
	# The option keeps jumps off 32-byte boundaries, as /QIntel-jcc-erratum does: on the Skylake family such a jump is not held
	# in the decoded cache, and the kernels' speed changes by up to 20% with where their jumps fall.
	# Requires a build without LTO: the assembler takes the option, and with LTO it runs at the link, where a per-file option is lost.
	linux {
		contains(QMAKE_COMPILER, clang): AVX2_KERNEL_FLAGS = -mbranches-within-32B-boundaries
		else: AVX2_KERNEL_FLAGS = -Wa,-mbranches-within-32B-boundaries
		avx2Compiler.commands = $(CXX) -c $(CXXFLAGS) $(INCPATH) $$AVX2_KERNEL_FLAGS -o ${QMAKE_FILE_OUT} ${QMAKE_FILE_IN}
	}
	contains(QMAKE_COMPILER, clang_cl) {
		avx2Compiler.commands = $(CXX) -c $(CXXFLAGS) $(INCPATH) /clang:-mbranches-within-32B-boundaries -Fo${QMAKE_FILE_OUT} ${QMAKE_FILE_IN}
	}
}

# A level with commands above builds its kernel file through an extra compiler of its own, any other as an ordinary source
for(kernelLevel, $$list(avx2 avx)) {
	kernelFile = $$PWD/cimageresizer_simd_$${kernelLevel}.cpp
	isEmpty($${kernelLevel}Compiler.commands) {
		SOURCES += $$kernelFile
	} else {
		$${kernelLevel}Compiler.name = $$upper($$kernelLevel) kernels
		$${kernelLevel}Compiler.input = $${kernelLevel}KernelSources
		$${kernelLevel}Compiler.dependency_type = TYPE_C
		$${kernelLevel}Compiler.variable_out = OBJECTS
		$${kernelLevel}Compiler.output = $${OBJECTS_DIR}/${QMAKE_FILE_BASE}$${first(QMAKE_EXT_OBJ)}
		QMAKE_EXTRA_COMPILERS += $${kernelLevel}Compiler

		$${kernelLevel}KernelSources = $$kernelFile
		OTHER_FILES += $$kernelFile
	}
}
