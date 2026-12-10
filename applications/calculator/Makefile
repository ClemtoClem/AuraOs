# ============================================================================
# Makefile - application Calculatrice d'AuraOS
# ============================================================================

APP     := calculator
ROOT    := ../..
ARCH    ?= x86_64
BUILD   ?= $(ROOT)/build/apps/$(ARCH)/$(APP)
CXX     ?= c++
AR      ?= ar

CXXFLAGS ?= -std=c++23 -ffreestanding -nostdlib -nostdinc++ \
            -fno-stack-protector -fno-pic -fno-pie \
            -fno-exceptions -fno-rtti -fno-threadsafe-statics -fcheck-new \
            -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion \
            -O2 -DBAREMETAL -MMD -MP \
            -I$(ROOT)/userland/include -I$(ROOT)/kernel/include \
            -I$(ROOT)/kernel/include/std -Iinclude

SOURCES := $(wildcard src/*.cpp)
OBJECTS := $(patsubst src/%.cpp,$(BUILD)/%.o,$(SOURCES))
DEPS    := $(OBJECTS:.o=.d)

.PHONY: all clean
all: $(BUILD)/lib$(APP).a

$(BUILD)/lib$(APP).a: $(OBJECTS)
	@mkdir -p $(dir $@)
	@echo "[AR:APP] $@"
	@$(AR) rcs $@ $(OBJECTS)

$(BUILD)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:APP] $<"
	@$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	@rm -rf $(BUILD)

-include $(DEPS)
