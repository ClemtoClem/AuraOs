# ============================================================================
# app.mk - regles communes des applications d'AuraOS
#
# Chaque applications/<nom>/Makefile se reduit a :
#     APP := <nom>
#     include ../app.mk
#
# Construite seule avec `make` depuis son repertoire, ou par le Makefile
# racine qui passe ARCH, BUILD, CXX, AR et les drapeaux exacts de la cible.
# Le resultat est une archive statique : le Makefile principal la lie avec
# --whole-archive pour que le descripteur de la section user_apps soit
# toujours embarque.
# ============================================================================

ROOT    := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
ARCH    ?= x86_64
BUILD   ?= $(ROOT)/build/apps/$(ARCH)/$(APP)
CXX     ?= c++
AR      ?= ar

# Drapeaux de secours pour une compilation manuelle depuis le repertoire de
# l'application. Le Makefile racine fournit ceux de l'architecture choisie.
CXXFLAGS ?= -std=c++23 -ffreestanding -nostdlib -nostdinc++ \
            -fno-stack-protector -fno-pic -fno-pie \
            -fno-exceptions -fno-rtti -fno-threadsafe-statics -fcheck-new \
            -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion \
            -O2 -DBAREMETAL -MMD -MP \
            -I$(ROOT)/userland/include -I$(ROOT)/kernel/include \
            -I$(ROOT)/kernel/include/std -Iinclude -Itests

# Arborescence d'une application : include/ (API), src/ (implementation) et
# tests/ (cas REGISTER_TEST). Les objets de test vont dans un sous-dossier
# distinct pour ne jamais écraser un objet de src/ homonyme.
SRC_SOURCES  := $(wildcard src/*.cpp)
TEST_SOURCES := $(wildcard tests/*.cpp)
OBJECTS      := $(patsubst src/%.cpp,$(BUILD)/%.o,$(SRC_SOURCES)) \
                $(patsubst tests/%.cpp,$(BUILD)/tests/%.o,$(TEST_SOURCES))
DEPS         := $(OBJECTS:.o=.d)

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

$(BUILD)/tests/%.o: tests/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:APP] $<"
	@$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	@rm -rf $(BUILD)

-include $(DEPS)
