# ============================================================================
# Makefile - application Terminal d'AuraOS
#
# Construite seule avec `make` depuis ce repertoire, ou par le Makefile racine
# qui lui passe ARCH, BUILD, CXX, AR et les drapeaux de la cible. Le resultat
# est une archive statique : le Makefile principal la lie avec --whole-archive
# pour que le descripteur de la section user_apps soit toujours embarque.
# ============================================================================

APP     := explorer
ROOT    := ../..
ARCH    ?= x86_64
BUILD   ?= $(ROOT)/build/apps/$(ARCH)/$(APP)
CXX     ?= c++
AR      ?= ar

# Drapeaux de secours pour une compilation manuelle depuis ce repertoire.
# Le Makefile racine fournit les drapeaux exacts de l'architecture choisie.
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
