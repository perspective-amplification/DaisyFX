# Project Name
TARGET = Perspective
APP_TYPE = BOOT_SRAM

# Sources
CPP_SOURCES = application.cpp hardware.cpp ui/knob.cpp ui/switch.cpp ui/encoder.cpp ui/uieventhandler.cpp ui/ui.cpp perspective.cpp sounds.cpp configlimits.cpp globalsettings.cpp pedal/pedalstore.cpp pedal/pedalsettings.cpp pedal/effectbuilder.cpp pedal/soundlist.cpp pedal/applink.cpp pedal/uploadmarkerram.cpp
CPP_SOURCES += effects/effect.cpp effects/tempoeffect.cpp effects/compoundeffect.cpp
CPP_SOURCES += parameters/effectparameter.cpp parameters/valueparameter.cpp parameters/enumparameter.cpp parameters/timeparameter.cpp parameters/integerparameter.cpp
CPP_SOURCES += effects/choruseffect.cpp effects/delayeffect.cpp effects/moddelayeffect.cpp effects/flangereffect.cpp effects/reverbeffect.cpp effects/waheffect.cpp
CPP_SOURCES += effects/autowaheffect.cpp effects/autowahv2effect.cpp effects/motorwaheffect.cpp effects/phasereffect.cpp effects/tremoloeffect.cpp effects/tunereffect.cpp effects/slapbackdelayeffect.cpp effects/twelvestringeffect.cpp effects/compressoreffect.cpp
CPP_SOURCES += effects/noisegateeffect.cpp effects/driveeffect.cpp effects/tonestackeffect.cpp effects/filtereffect.cpp effects/detuneeffect.cpp effects/cabsimeffect.cpp
CPP_SOURCES += version.cpp
CPP_SOURCES += core/link/cobs.cpp core/link/crc16.cpp core/link/link.cpp core/link/log.cpp core/link/usbport.cpp
CPP_SOURCES += core/describe/description.cpp
CPP_SOURCES += core/storage/crc32.cpp core/storage/slotstore.cpp core/storage/qspiflash.cpp
CPP_SOURCES += core/chain/chain.cpp core/config/config.cpp effects/blockeffect.cpp effects/chaineffect.cpp effects/primitivefactory.cpp
CPP_SOURCES += dependencies/DaisySeedGFX2/TFT_SPI.cpp dependencies/DaisySeedGFX2/GFX.cpp dependencies/DaisySeedGFX2/cDisplay.cpp

OPT = -O3

# Build target: 'stereo' for the stereo effects platform, 'amp' for the mono
# FX + cab sim platform. See platform.h. This is the single point of control:
# platform.h refuses to compile if neither define reaches it.
PLATFORM ?= stereo

ifeq ($(PLATFORM),stereo)
C_DEFS = -DPERSPECTIVE_PLATFORM_STEREO
else ifeq ($(PLATFORM),amp)
C_DEFS = -DPERSPECTIVE_PLATFORM_AMP
else
$(error PLATFORM must be 'stereo' or 'amp', got '$(PLATFORM)')
endif

# Each platform gets its own build directory, so switching PLATFORM cannot
# leave objects from the other one behind (and the test builds their own,
# build-<platform>-cputest and build-amp-cabirtest).
#
# BUILD_DIR has to arrive as a command-line assignment: the core makefile sets
# it with '=' (which would clobber anything we set before the include) and uses
# it in rule targets, which expand at parse time (so setting it after is too
# late). Only a command-line value beats both. When one has not been given we
# re-invoke make once, supplying it.
ifeq ($(origin BUILD_DIR),undefined)

PERSPECTIVE_GOALS := $(or $(MAKECMDGOALS),all)

.PHONY: $(PERSPECTIVE_GOALS)
$(PERSPECTIVE_GOALS):
	@$(MAKE) --no-print-directory PLATFORM=$(PLATFORM) BUILD_DIR=build-$(PLATFORM)$(if $(filter 1,$(CPU_LIMIT_TEST)),-cputest)$(if $(filter 1,$(CAB_IR_TEST)),-cabirtest) $@

else

# Firmware build identifier, reported to the control app (see version.cpp).
# The escaped quotes work whether make runs commands through sh or cmd.
PERSPECTIVE_GIT_DESCRIBE := $(strip $(shell git describe --tags --match "v*" --always --dirty))

# CPU_LIMIT_TEST=1: the measurement check's test build (step 7), which builds
# chains up to 96% of a block (configlimits.h). Its own build directory, and
# a version ending in -cputest, so it is never taken for a release.
ifeq ($(CPU_LIMIT_TEST),1)
C_DEFS += -DPERSPECTIVE_CPU_LIMIT_TEST
PERSPECTIVE_GIT_DESCRIBE := $(PERSPECTIVE_GIT_DESCRIBE)-cputest
endif

# CAB_IR_TEST=1, amp only: the measurement check's other test build (step 9),
# which times convolution with a cab impulse response and plays it. Its
# version ends in -cabirtest. CMSIS-DSP is compiled only here: just the files
# a 128-point real FFT needs.
ifeq ($(CAB_IR_TEST),1)
ifneq ($(PLATFORM),amp)
$(error CAB_IR_TEST needs PLATFORM=amp: only the amp build has a cab)
endif
C_DEFS += -DPERSPECTIVE_CAB_IR_TEST
PERSPECTIVE_GIT_DESCRIBE := $(PERSPECTIVE_GIT_DESCRIBE)-cabirtest
CPP_SOURCES += effects/cabconvolver.cpp pedal/cabirtest.cpp
CMSIS_SOURCES = TransformFunctions/arm_rfft_fast_f32.c TransformFunctions/arm_rfft_fast_init_f32.c
CMSIS_SOURCES += TransformFunctions/arm_cfft_f32.c TransformFunctions/arm_cfft_init_f32.c
CMSIS_SOURCES += TransformFunctions/arm_cfft_radix8_f32.c TransformFunctions/arm_bitreversal2.c
CMSIS_SOURCES += CommonTables/arm_common_tables.c CommonTables/arm_const_structs.c
C_SOURCES += $(addprefix dependencies/CMSIS-DSP/Source/,$(CMSIS_SOURCES))
# Before libDaisy's include paths: it has a CMSIS-DSP of its own
C_INCLUDES = -Idependencies/CMSIS-DSP/Include -Idependencies/CMSIS-DSP/PrivateInclude
endif
C_DEFS += -DFIRMWARE_GIT_DESCRIBE=\"$(or $(PERSPECTIVE_GIT_DESCRIBE),unknown)\"

# Library Locations
LIBDAISY_DIR ?= dependencies/libDaisy
DAISYSP_DIR ?= dependencies/DaisySP
DAISYSP_LGPL_DIR ?= dependencies/DaisySP/DaisySP-LGPL
DAISYGFX2_DIR ?= dependencies/DaisySeedGFX2
CMSIS_DSP_DIR ?= dependencies/CMSIS-DSP
USE_DAISYSP_LGPL=1
LDFLAGS = -u _printf_float

CPP_STANDARD = -std=gnu++20

# Core location, and generic makefile.
SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core
include $(SYSTEM_FILES_DIR)/Makefile

# Add library paths for DaisySP LGPL
LDFLAGS += -L$(DAISYSP_DIR)/DaisySP-LGPL/build

C_INCLUDES += -I$(DAISYSP_DIR)/src
C_INCLUDES += -I$(DAISYSP_LGPL_DIR)/src
C_INCLUDES += -I$(DAISYGFX2_DIR)
C_INCLUDES += -I$(CMSIS_DSP_DIR)/Include

# Build dependencies
.PHONY: libdaisy daisysp daisysp-lgpl libs

# BUILD_DIR reaches us as a command-line assignment, and make propagates those
# to sub-makes, so the dependencies would try to build into our platform
# directory. Pin each back to its own default.
libdaisy:
	$(MAKE) -C $(LIBDAISY_DIR) BUILD_DIR=build

daisysp: libdaisy
	$(MAKE) -C $(DAISYSP_DIR) BUILD_DIR=build

daisysp-lgpl: daisysp
	$(MAKE) -C $(DAISYSP_LGPL_DIR) BUILD_DIR=build

libs: libdaisy daisysp daisysp-lgpl

# Rebuild the version on every build so the git description stays current.
.PHONY: FORCE
FORCE:
$(BUILD_DIR)/version.o: FORCE

# Make sure libraries are built before linking
$(BUILD_DIR)/$(TARGET).elf: libs

endif # BUILD_DIR supplied on the command line
