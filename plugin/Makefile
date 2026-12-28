DPF ?= ../DPF
NAME = VocalRoll
FILES_DSP = Plugin.cpp
FILES_UI = UI.cpp
UI_TYPE = opengl
ifeq ($(WINDOWS),true)
EXTRA_LIBS += -lole32 -lwinhttp -lwinmm
endif
CXXFLAGS += -I$(DPF)
include $(DPF)/Makefile.plugins.mk
TARGETS = vst3
all: $(TARGETS)
