# ============================================================================
# Makefile - Kernel bare-metal cross-architecture C++
#
# Tout ce qui depend de l'architecture est isole dans
# kernel/src/arch/<ARCH>/arch.mk : compilateur, assembleur, drapeaux, script
# d'edition de liens et facon de demarrer la machine. Ce fichier-ci ne connait
# que la structure du projet.
#
#   make            construit l'image amorcable pour ARCH (x86_64 par defaut)
#   make ARCH=aarch64
#   make run        lance QEMU sur l'image produite
#   make clean / re / help
# ============================================================================

OSDIR     := os
KERNELDIR := kernel
BUILDDIR  := build
BINDIR    := $(BUILDDIR)/bin
ISODIR    := $(BUILDDIR)/iso
ISOTMP    := $(BUILDDIR)/isotmp
GRUBCFG   := grub.cfg

ARCH ?= x86_64
KERNEL_ARCH_DIR := $(KERNELDIR)/src/arch/$(ARCH)

# Verification de l'architecture
ifeq ($(wildcard $(KERNEL_ARCH_DIR)/arch.mk),)
  $(error ARCH='$(ARCH)' inconnue : $(KERNEL_ARCH_DIR)/arch.mk introuvable)
endif
include $(KERNEL_ARCH_DIR)/arch.mk

CXX := $(ARCH_CXX)
LD  := $(ARCH_LD)
AS  := $(ARCH_AS)

KERNEL_BIN := $(BINDIR)/kernel-$(ARCH).bin
KERNEL_IMG := $(BINDIR)/kernel-$(ARCH).img
ISO        := $(ISODIR)/AuraOS-$(ARCH).iso
LINKER     := $(ARCH_LINKER)

# ----------------------------------------------------------------------------
# Drapeaux de compilation
# ----------------------------------------------------------------------------
# -ffreestanding : pas de bibliotheque standard, pas d'hypothese sur main().
# -fno-exceptions / -fno-rtti : le C++ bare-metal ne dispose d'aucun runtime.
# -nostdinc++ : la libstdc++ de l'hote est compilee pour l'hote ; le projet
#               fournit ses propres <cstdint>, <cstddef> et <cstdarg> dans
#               kernel/include/std/.
CXX_BASE_FLAGS := -std=c++20 -ffreestanding -nostdlib -nostdinc++ \
                  -fno-stack-protector -fno-pic -fno-pie \
                  -fno-exceptions -fno-rtti -fno-threadsafe-statics \
                  -Wall -Wextra -O2 \
                  -DBAREMETAL -D$(ARCH_DEFINE) -DARCH_NAME=\"$(ARCH)\" \
                  -MMD -MP

KERNEL_PUBLIC_INCLUDE_DIRS := $(shell find $(KERNELDIR)/include -type d 2>/dev/null)
KERNEL_PUBLIC_INCLUDES     := $(addprefix -I,$(KERNEL_PUBLIC_INCLUDE_DIRS))

# Chemins d'inclusion
KERNEL_CORE_CXXFLAGS := $(CXX_BASE_FLAGS) $(ARCH_CXXFLAGS) $(KERNEL_PUBLIC_INCLUDES)
KERNEL_ARCH_CXXFLAGS := $(KERNEL_CORE_CXXFLAGS) -I$(KERNEL_ARCH_DIR)/include
OS_CXXFLAGS          := $(CXX_BASE_FLAGS) $(ARCH_CXXFLAGS) -I$(OSDIR)/include \
                        $(KERNEL_PUBLIC_INCLUDES)

ASFLAGS := $(ARCH_ASFLAGS)

# ----------------------------------------------------------------------------
# Sources
# ----------------------------------------------------------------------------
# Seuls les fichiers de l'architecture selectionnee sont compiles : les autres
# arch/ ne sont jamais vus par le compilateur.
KERNEL_ASM_SRCS := $(shell find $(KERNEL_ARCH_DIR) -name '*.$(ARCH_ASM_EXT)' 2>/dev/null)
KERNEL_CXX_SRCS := $(KERNELDIR)/src/main.cpp \
                   $(shell find $(KERNELDIR)/src/core $(KERNEL_ARCH_DIR) -name '*.cpp' 2>/dev/null)
OS_CXX_SRCS     := $(shell find $(OSDIR) -name '*.cpp' 2>/dev/null)

# Objets
KERNEL_ASM_OBJS := $(patsubst $(KERNELDIR)/%.$(ARCH_ASM_EXT),$(BINDIR)/$(ARCH)/kernel/%.o,$(KERNEL_ASM_SRCS))
KERNEL_CXX_OBJS := $(patsubst $(KERNELDIR)/%.cpp,$(BINDIR)/$(ARCH)/kernel/%.o,$(KERNEL_CXX_SRCS))
OS_CXX_OBJS     := $(patsubst $(OSDIR)/%.cpp,$(BINDIR)/$(ARCH)/os/%.o,$(OS_CXX_SRCS))

DEPS := $(KERNEL_CXX_OBJS:.o=.d) $(OS_CXX_OBJS:.o=.d)

# ----------------------------------------------------------------------------
# Configuration QEMU
# ----------------------------------------------------------------------------
QEMU      := $(ARCH_QEMU)
QEMU_OPTS ?= $(ARCH_QEMU_OPTS)

KVM_AVAILABLE := $(shell [ -r /dev/kvm ] && [ -w /dev/kvm ] && echo yes || echo no)
ifeq ($(ARCH)-$(KVM_AVAILABLE),x86_64-yes)
  QEMU_CPU_OPTS ?= -enable-kvm -cpu host
else
  QEMU_CPU_OPTS ?=
endif

.PHONY: all kernel image run clean re help

# Trois façons de démarrer selon l'architecture :
#   iso : image amorçable GRUB2 (x86_64)
#   raw : binaire brut chargé tel quel par QEMU (aarch64)
#   elf : ELF confié au firmware, qui le relaie (riscv64/OpenSBI)
ifeq ($(ARCH_BOOT_MEDIA),iso)
all: $(ISO)
else ifeq ($(ARCH_BOOT_MEDIA),raw)
all: $(KERNEL_IMG)
else
all: $(KERNEL_BIN)
endif

# ----------------------------------------------------------------------------
# Assemblage
# ----------------------------------------------------------------------------
$(BINDIR)/$(ARCH)/kernel/%.o: $(KERNELDIR)/%.$(ARCH_ASM_EXT)
	@mkdir -p $(dir $@)
	@echo "[AS]     $<"
	@$(AS) $(ASFLAGS) $< -o $@

# ----------------------------------------------------------------------------
# Compilation C++
# ----------------------------------------------------------------------------
# Le code d'architecture voit en plus ses en-tetes prives (arch/<ARCH>/include).
$(BINDIR)/$(ARCH)/kernel/src/arch/%.o: $(KERNELDIR)/src/arch/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:KA] $<"
	@$(CXX) $(KERNEL_ARCH_CXXFLAGS) -c $< -o $@

$(BINDIR)/$(ARCH)/kernel/%.o: $(KERNELDIR)/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:K]  $<"
	@$(CXX) $(KERNEL_CORE_CXXFLAGS) -c $< -o $@

$(BINDIR)/$(ARCH)/os/%.o: $(OSDIR)/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:OS] $<"
	@$(CXX) $(OS_CXXFLAGS) -c $< -o $@

# ----------------------------------------------------------------------------
# Edition de liens
# ----------------------------------------------------------------------------
# Le noyau est d'abord lie partiellement : cela permet de verifier qu'il se
# suffit a lui-meme, independamment de la couche OS.
KERNEL_PART := $(BINDIR)/$(ARCH)/kernel.part.o

$(KERNEL_PART): $(KERNEL_ASM_OBJS) $(KERNEL_CXX_OBJS)
	@mkdir -p $(dir $@)
	@echo "[LD -r]  $@"
	@$(LD) $(ARCH_LDFLAGS) -r -o $@ $(KERNEL_ASM_OBJS) $(KERNEL_CXX_OBJS)

kernel: $(KERNEL_PART)
	@echo "[OK] Noyau compile (ARCH=$(ARCH))."

$(KERNEL_BIN): $(KERNEL_PART) $(OS_CXX_OBJS) $(LINKER)
	@mkdir -p $(dir $@)
	@echo "[LD]     $@"
	@$(LD) $(ARCH_LDFLAGS) -T $(LINKER) -o $@ $(KERNEL_PART) $(OS_CXX_OBJS)

image: $(KERNEL_BIN)

# ----------------------------------------------------------------------------
# Image brute (architectures sans chargeur : QEMU la depose telle quelle en RAM)
# ----------------------------------------------------------------------------
$(KERNEL_IMG): $(KERNEL_BIN)
	@echo "[IMG]    $@"
	@$(ARCH_OBJCOPY) -O binary $< $@

# ----------------------------------------------------------------------------
# Image ISO (x86_64 uniquement : AArch64 est demarre directement par QEMU)
# ----------------------------------------------------------------------------
$(ISO): $(KERNEL_BIN) $(GRUBCFG)
	@echo "[ISO]    $@"
	@mkdir -p $(ISOTMP)/boot/grub $(ISODIR)
	@cp $(KERNEL_BIN) $(ISOTMP)/boot/kernel.bin
	@cp $(GRUBCFG) $(ISOTMP)/boot/grub/grub.cfg
	@grub-mkrescue -o $@ $(ISOTMP) >/dev/null 2>&1
	@rm -rf $(ISOTMP)
	@echo "== ISO generee : $@ =="

# ----------------------------------------------------------------------------
# Execution
# ----------------------------------------------------------------------------
ifeq ($(ARCH_BOOT_MEDIA),iso)
run: $(ISO)
	env -u GTK_PATH -u GTK_IM_MODULE_FILE \
	    $(QEMU) -cdrom $(ISO) $(QEMU_CPU_OPTS) $(QEMU_OPTS)
else ifeq ($(ARCH_BOOT_MEDIA),raw)
run: $(KERNEL_IMG)
	$(QEMU) -kernel $(KERNEL_IMG) $(QEMU_CPU_OPTS) $(QEMU_OPTS)
else
run: $(KERNEL_BIN)
	$(QEMU) -kernel $(KERNEL_BIN) $(QEMU_CPU_OPTS) $(QEMU_OPTS)
endif

clean:
	rm -rf $(BUILDDIR)
	@echo "== Repertoires generes supprimes =="

re: clean all

help:
	@echo "Cibles :"
	@echo "  all     Construit l'image amorcable (ARCH=$(ARCH))"
	@echo "  kernel  Lie partiellement le noyau seul"
	@echo "  run     Demarre QEMU sur l'image produite"
	@echo "  clean   Supprime $(BUILDDIR)/"
	@echo "  re      clean puis all"
	@echo ""
	@echo "Architectures disponibles :"
	@ls -1 $(KERNELDIR)/src/arch | sed 's/^/  ARCH=/'

-include $(DEPS)
