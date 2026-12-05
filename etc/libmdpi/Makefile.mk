# Copyright (C) 2023-2026 Politecnico di Milano
#
# Part of the PandA/Bambu MDPI Library, under the Apache License v2.0 with LLVM Exceptions.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
#    author Michele Fiorito <michele.fiorito@polimi.it>
#

default: all

check_defined = $(strip $(foreach 1,$1, $(call __check_defined,$1,$(strip $(value 2)))))
__check_defined = $(if $(value $1),, $(error Undefined $1$(if $2, ($2))))

libmdpi_root := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
panda_includes := $(libmdpi_root)/../../../include/panda

$(call check_defined, CC)         # PandA Bambu HLS frontend compiler
$(call check_defined, TOP_FNAME)  # top function mangled name
$(call check_defined, MTOP_FNAME) # top function mangled name with __m_ prefix
$(call check_defined, SIM_DIR)    # HLS_output/simulation absolute path
$(call check_defined, BEH_DIR)    # HLS_output/<sim_id>_beh absolute path

###
# The following variables may also be defined:
#   SRCS       : PandA Bambu HLS input source files
#   BEH_CC     : alternative compiler for libmdpi compilation
#   CFLAGS     : compilation flags for C sources and generated wrapper/TB files
#   CPP_CFLAGS : compilation flags for C++ sources in SRCS and TB_SRCS
#   BEH_CFLAGS : includes and defines for svdpi.h
#   TB_CFLAGS  : additional compilation flags for TB_SRCS
#   TB_SRCS    : additional testbench source files
#   PP_SRC     : pretty print source file
#   RAMULATOR_ENABLED : true when the generated testbench uses Ramulator
###

### Environment below is automatically populated, do not override

V ?= 0
ifeq ($(V), 0)
   Q = @
else
   Q =
endif

override SRCS := $(abspath $(filter-out %.bambuir, $(SRCS)))
override TB_SRCS := $(abspath $(TB_SRCS))
CPP_CFLAGS ?= $(CFLAGS)
SRC_DIR := $(shell echo "$(SRCS)" | sed 's/ /\n/g' | sed -e '$$!{N;s/^\(.*\).*\n\1.*$$/\1\n\1/;D;}' | sed 's/\(.*\)\/.*/\1/')
TB_SRC_DIR := $(shell echo "$(TB_SRCS)" | sed 's/ /\n/g' | sed -e '$$!{N;s/^\(.*\).*\n\1.*$$/\1\n\1/;D;}' | sed 's/\(.*\)\/.*/\1/')
BUILD_DIR := $(SIM_DIR)/build
OBJ_DIR := $(BUILD_DIR)/obj
TB_OBJ_DIR := $(BUILD_DIR)/tb
MDPI_OBJ_DIR := $(BUILD_DIR)/mdpi

DRIVER_SRC := $(libmdpi_root)/mdpi_driver.cpp
MDPI_SRCS := $(libmdpi_root)/mdpi.c
WRAPPER_MDPI_SRC := $(SIM_DIR)/mdpi_wrapper.cpp

OBJS := $(patsubst $(SRC_DIR)/%,$(OBJ_DIR)/%.o, $(SRCS))
TB_OBJS := $(patsubst $(TB_SRC_DIR)/%,$(TB_OBJ_DIR)/%.o, $(TB_SRCS))
DRIVER_OBJ := $(patsubst %,$(MDPI_OBJ_DIR)/%.o, $(notdir $(DRIVER_SRC)))
WRAPPER_MDPI_OBJ := $(patsubst %,$(MDPI_OBJ_DIR)/%.o, $(notdir $(WRAPPER_MDPI_SRC)))
WRAPPER_CSROA_OBJ := $(patsubst %,$(MDPI_OBJ_DIR)/%.o, $(notdir $(WRAPPER_CSROA_SRC)))
WRAPPER_OBJ := $(WRAPPER_MDPI_OBJ) $(WRAPPER_CSROA_OBJ)

TB_CPP_CFLAGS := $(patsubst -fno-exceptions,,$(CPP_CFLAGS)) $(TB_CFLAGS)
override TB_CFLAGS := $(patsubst -fno-exceptions,,$(CFLAGS)) $(TB_CFLAGS)
MDPI_CFLAGS := $(BEH_CFLAGS) -D_GNU_SOURCE -isystem$(panda_includes)
LIB_CFLAGS := $(MDPI_CFLAGS)
ifdef BEH_CC
	LIB_CFLAGS += $(shell if basename $(BEH_CC) | grep -q '++'; then echo -std=c++14; else echo -std=c11; fi)
endif
DRIVER_CFLAGS := $(shell echo "$(TB_CFLAGS)" | grep -oE '(-mx?[0-9]+)')
DRIVER_CFLAGS += $(shell echo "$(TB_CFLAGS)" | grep -oE '( (-I|-isystem) ?[^ ]+)' | tr '\n' ' ')
DRIVER_CFLAGS += $(shell echo "$(TB_CFLAGS)" | grep -oE '( -D(\\.|[^ ])+)' | tr '\n' ' ')
DRIVER_CFLAGS += $(MDPI_CFLAGS) -std=c++14 -fno-exceptions

# RAMULATOR2_DIR is a standard installation prefix, not a source directory, and
# overrides the defaults below. An installed Bambu built with
# PANDA_BUILD_RAMULATOR ships one under <libdir>/panda/ramulator (this file is
# <prefix>/share/panda/libmdpi/Makefile.mk); source checkouts fall back to the
# in-tree submodule's local installation.
# Each pattern is sorted on its own (GNU make < 4.3 does not sort wildcard), in the
# order find-shipped-ramulator.sh and the regression drivers use; the first prefix
# with both the headers and the library wins.
ramulator_prefixes := $(abspath $(sort $(wildcard $(libmdpi_root)/../../../lib*/panda/ramulator)) \
                                $(sort $(wildcard $(libmdpi_root)/../../../lib/*/panda/ramulator)))
ramulator_prefixes += $(abspath $(libmdpi_root)/../../ext/ramulator2-no-spdlog/install)
ifneq (,$(BAMBU_HLS))
ramulator_prefixes += $(abspath $(BAMBU_HLS)/../ext/ramulator2-no-spdlog/install)
endif
ramulator_library = $(firstword $(wildcard $(1)/lib/libramulator.so $(1)/lib64/libramulator.so $(1)/lib/*/libramulator.so))
RAMULATOR2_DIR ?= $(firstword $(foreach prefix,$(ramulator_prefixes),$(if $(and $(wildcard $(prefix)/include/ramulator/base/config.h),$(call ramulator_library,$(prefix))),$(prefix))))
RAMULATOR2_LIBDIR ?= $(patsubst %/,%,$(dir $(call ramulator_library,$(RAMULATOR2_DIR))))
ifeq ($(RAMULATOR_ENABLED),true)
ifneq (,$(wildcard $(RAMULATOR2_LIBDIR)/libramulator.so))
	DRIVER_CFLAGS := $(filter-out -fno-exceptions -std=c++14,$(DRIVER_CFLAGS))
	DRIVER_CFLAGS += -DHAVE_RAMULATOR2 -I$(RAMULATOR2_DIR)/include/ramulator -I$(RAMULATOR2_DIR)/include -std=c++20 -fexceptions
endif
endif

WRAPPER_CFLAGS := $(MDPI_CFLAGS) -std=c++14 -fno-exceptions $(shell echo "$(CFLAGS)" | sed -E 's/(^|[[:space:]])-x[[:space:]]+[^[:space:]]+/\1/g; s/(^|[[:space:]])-x[^[:space:]]+/\1/g; s/(-{1,2}std=(c|gnu)([0-9]+|\+\+(0|9)([0-9]|x)))//g') -DLIBMDPI_DRIVER
ifdef PP_SRC
	ifneq ($(TOP_FNAME),main)
		ifndef MPPTOP_FNAME
			$(error Undefined MPPTOP_FNAME)
		endif
		WRAPPER_CFLAGS += -DPP_VERIFICATION
		PP_OBJ := $(patsubst %,$(OBJ_DIR)/%.pp.o,$(notdir $(PP_SRC)))
	endif
endif

PP_CFLAGS := -fno-strict-aliasing $(shell if basename "$(CC)" | grep -q clang; then echo -Wno-error=int-conversion; fi)
PP_CFLAGS += $(shell if [ ! -z "$$(basename $(CC) | grep clang)" ]; then echo "-fbracket-depth=1024"; fi)

DRIVER_LDFLAGS := $(shell echo "$(TB_CFLAGS)" | grep -oE '(-mx?[0-9]+)')
DRIVER_LDFLAGS += $(shell echo " $(TB_CFLAGS)" | grep -oE '( -(L|l|Wl)(\\.|[^ ])+)' | tr '\n' ' ')
DRIVER_LDFLAGS += $(shell echo :$$LD_LIBRARY_PATH | sed 's/:$$//' | sed 's/:/ -L/g')
DRIVER_LDFLAGS += $(shell if basename $(CC) | grep -v '++' | grep -q 'clang'; then echo --driver-mode=g++; fi)
DRIVER_LDFLAGS += $(shell if basename $(CC) | grep -v '++' | grep -qv 'clang'; then echo -lstdc++; fi)
DRIVER_LDFLAGS += -lpthread -lm -ldl

# Ramulator2 link flags
ifeq ($(RAMULATOR_ENABLED),true)
ifneq (,$(wildcard $(RAMULATOR2_LIBDIR)/libramulator.so))
	DRIVER_LDFLAGS += -L$(RAMULATOR2_LIBDIR) -Wl,-rpath,$(RAMULATOR2_LIBDIR) -lramulator
endif
endif

LIB_LDFLAGS :=
ifeq ($(BEH_CC),xsc)
	LIB_CFLAGS := $(addprefix -gcc_compile_options=, $(LIB_CFLAGS))
	LIB_LDFLAGS := -work $(shell realpath --relative-to $(libmdpi_root) $(BEH_DIR)) $(addprefix -gcc_link_options=, $(LIB_LDFLAGS))
else
	LIB_LDFLAGS += -shared -fPIC -Bsymbolic -Wl,-z,defs
endif

REDEFINE_SYS := --redefine-sym exit=__m_exit --redefine-sym abort=__m_abort --redefine-sym __assert_fail=__m_assert_fail
REDEFINE_TOP := --weaken --redefine-sym $(TOP_FNAME)=$(MTOP_FNAME)
WEAKEN_TOP := -W $(TOP_FNAME)

DRIVER_DYN_LIB := $(SIM_DIR)/libmdpi_driver.so
DRIVER_STATIC_LIB := $(SIM_DIR)/libmdpi_driver.a
MDPI_LIB := $(BEH_DIR)/libmdpi.so
TB_TARGET := $(SIM_DIR)/testbench

.PHONY: all libmdpi dyn_driver static_driver testbench clean

all: dyn_driver

libmdpi: $(MDPI_LIB)

dyn_driver: $(DRIVER_DYN_LIB) libmdpi

static_driver: $(DRIVER_STATIC_LIB) libmdpi

testbench: $(TB_TARGET) libmdpi

clean:
	@rm -rf $(BUILD_DIR) $(DRIVER_DYN_LIB) $(DRIVER_STATIC_LIB) $(MDPI_LIB)

$(MDPI_LIB): $(MDPI_SRCS)
ifdef BEH_CC
	@echo "Compiling $(notdir $@)"
	$(Q)$(BEH_CC) $(LIB_CFLAGS) -o $@ $^ $(LIB_LDFLAGS)
endif

$(OBJ_DIR)/%.o: $(SRC_DIR)/%
	@echo "Compiling $(notdir $<)"
	$(Q)mkdir -p $$(dirname $@)
	$(Q)$(CC) $(if $(filter-out .F% .f%,$(suffix $(<F))),-MMD -MP -MT $(patsubst %.o,%.d, $@),) $(if $(filter .ii .cc .cp .cxx .cpp .CPP .c++ .C,$(suffix $(<F))),$(CPP_CFLAGS),$(CFLAGS)) -fPIC -c -o $@ $<
	$(Q)objcopy $(REDEFINE_TOP) $@

$(TB_OBJ_DIR)/%.o: $(TB_SRC_DIR)/%
	@echo "Compiling testbench $(notdir $<)"
	$(Q)mkdir -p $$(dirname $@)
	$(Q)$(CC) $(if $(filter-out .F% .f%,$(suffix $(<F))),-MMD -MP -MT $(patsubst %.o,%.d, $@),) $(if $(filter .ii .cc .cp .cxx .cpp .CPP .c++ .C,$(suffix $(<F))),$(TB_CPP_CFLAGS),$(TB_CFLAGS)) -fPIC -c -o $@ $<
	$(Q)objcopy $(WEAKEN_TOP) $(REDEFINE_SYS) $@

$(PP_OBJ): $(PP_SRC)
	@echo "Compiling $(notdir $<)"
	$(Q)mkdir -p $$(dirname $@)
	$(Q)$(CC) $(CFLAGS) $(PP_CFLAGS) -fPIC -c -o $@ $<
	$(Q)objcopy --keep-global-symbol $(TOP_FNAME) $$(nm $@ | grep -o '[^[:space:]]*get_pc_thunk[^[:space:]]*' | sed 's/^/--keep-global-symbol /' | tr '\n' ' ') $@
	$(Q)objcopy --redefine-sym $(TOP_FNAME)=$(MPPTOP_FNAME) $@

$(WRAPPER_MDPI_OBJ): $(WRAPPER_MDPI_SRC) $(wildcard $(panda_includes)/mdpi/*.h) $(libmdpi_root)/Makefile.mk
	@echo "Compiling $(notdir $<)"
	$(Q)mkdir -p $$(dirname $@)
	$(Q)$(CC) $(WRAPPER_CFLAGS) -fPIC -c -o $@ $<

$(WRAPPER_CSROA_OBJ): $(WRAPPER_CSROA_SRC) $(wildcard $(panda_includes)/mdpi/*.h) $(libmdpi_root)/Makefile.mk
	@echo "Compiling $(notdir $<)"
	$(Q)mkdir -p $$(dirname $@)
	$(Q)$(CC) $(WRAPPER_CFLAGS) -fPIC -c -o $@ $<

$(DRIVER_OBJ): $(DRIVER_SRC) $(wildcard $(panda_includes)/mdpi/*.h) $(libmdpi_root)/Makefile.mk
	@echo "Compiling $(notdir $<)"
	$(Q)mkdir -p $$(dirname $@)
	$(Q)$(CC) $(DRIVER_CFLAGS) -fPIC -c -o $@ $<

$(DRIVER_DYN_LIB): $(OBJS) $(DRIVER_OBJ) $(WRAPPER_OBJ) $(PP_OBJ)
	@echo "Linking $(notdir $@)"
	$(Q)$(CC) -shared -o $@ $^ $(DRIVER_LDFLAGS)
	$(Q)objcopy $(REDEFINE_SYS) $@

$(DRIVER_STATIC_LIB): $(OBJS) $(DRIVER_OBJ) $(WRAPPER_OBJ) $(PP_OBJ)
	@echo "Packing $(notdir $@)"
	$(Q)ar rcs $@ $^
	$(Q)objcopy $(REDEFINE_SYS) $@

$(TB_TARGET): $(TB_OBJS) $(OBJS) $(DRIVER_OBJ) $(WRAPPER_OBJ) $(PP_OBJ)
	@echo "Linking $(notdir $@)"
	$(Q)$(CC) -o $@ $^ $(DRIVER_LDFLAGS)

-include $(patsubst %.o,%.d, $(filter-out %.ll, $(OBJS) $(TB_OBJS)))
