# ============================================================================
# Makefile - Kernel bare-metal cross-architecture C++ 
# ============================================================================

AS  := nasm
CXX := g++
LD  := ld

OSDIR     := os
KERNELDIR := kernel
INCDIR    := include
BINDIR    := build/bin
ISODIR    := build/iso
ISOTMP    := build/isotmp
LOGDIR    := build/log
LINKER    := linker.ld
GRUBCFG   := grub.cfg

KERNEL_BIN := $(BINDIR)/kernel.bin
ISO        := $(ISODIR)/AuraOS.iso
LOG_QEMU   := $(LOGDIR)/qemu.log
LOG_SERIAL := $(LOGDIR)/serial.log

ARCH ?= x86_64
KERNEL_ARCH_DIR := $(KERNELDIR)/src/arch/$(ARCH)

# Vérification de l'architecture
ifeq ($(wildcard $(KERNEL_ARCH_DIR)/arch.mk),)
  $(error ARCH='$(ARCH)' inconnue : $(KERNEL_ARCH_DIR)/arch.mk introuvable)
endif
include $(KERNEL_ARCH_DIR)/arch.mk

ASFLAGS := -f elf64 $(ARCH_ASFLAGS)

# Flags communs C++ bare-metal
# -fno-exceptions et -fno-rtti sont obligatoires en C++ sans OS
CXX_BASE_FLAGS := -std=c++20 -m64 -ffreestanding -fno-stack-protector -fno-pic \
           -fno-exceptions -fno-rtti -fno-threadsafe-statics \
           -mno-red-zone -mno-sse -mno-sse2 -mno-mmx \
           -nostdlib -Wall -Wextra -O2 -DBAREMETAL -DARCH=$(ARCH_DEFINE) -MMD -MP

KERNEL_PUBLIC_INCLUDE_DIRS := $(shell find $(KERNELDIR)/include -type d 2>/dev/null)
KERNEL_PUBLIC_INCLUDES     := $(addprefix -I,$(KERNEL_PUBLIC_INCLUDE_DIRS))

# Chemins d'inclusion
KERNEL_CORE_CXXFLAGS := $(CXX_BASE_FLAGS) $(KERNEL_PUBLIC_INCLUDES) -I$(KERNELDIR)/include
KERNEL_ARCH_CXXFLAGS := $(KERNEL_CORE_CXXFLAGS) -I$(KERNEL_ARCH_DIR)/include
OS_CXXFLAGS          := $(CXX_BASE_FLAGS) -I$(OSDIR)/include $(KERNEL_PUBLIC_INCLUDES)

# Sources
KERNEL_ASM_SRCS := $(shell find $(KERNELDIR)/src/core $(KERNEL_ARCH_DIR) -name '*.asm')
KERNEL_CXX_SRCS := $(shell find $(KERNELDIR)/src/core $(KERNEL_ARCH_DIR) -name '*.cpp')
OS_ASM_SRCS     := $(shell find $(OSDIR) -name '*.asm')
OS_CXX_SRCS     := $(shell find $(OSDIR) -name '*.cpp')

# Objets
KERNEL_ASM_OBJS := $(patsubst $(KERNELDIR)/%.asm,$(BINDIR)/kernel/%.o,$(KERNEL_ASM_SRCS))
KERNEL_CXX_OBJS := $(patsubst $(KERNELDIR)/%.cpp,$(BINDIR)/kernel/%.o,$(KERNEL_CXX_SRCS))
OS_ASM_OBJS     := $(patsubst $(OSDIR)/%.asm,$(BINDIR)/os/%.o,$(OS_ASM_SRCS))
OS_CXX_OBJS     := $(patsubst $(OSDIR)/%.cpp,$(BINDIR)/os/%.o,$(OS_CXX_SRCS))

CXX_OBJS := $(KERNEL_CXX_OBJS) $(OS_CXX_OBJS)
DEPS     := $(CXX_OBJS:.o=.d)

# Configuration QEMU
QEMU          := qemu-system-x86_64
QEMU_MEM      := 128
QEMU_OPTS     ?= -display sdl
QEMU_I2C_OPTS ?= -device i2c-echo,address=0x48

KVM_AVAILABLE := $(shell [ -r /dev/kvm ] && [ -w /dev/kvm ] && echo yes || echo no)
ifeq ($(KVM_AVAILABLE),yes)
  QEMU_CPU_OPTS ?= -enable-kvm -cpu host
else
  QEMU_CPU_OPTS ?=
endif

.PHONY: all kernel run test clean re help

all: $(ISO)

# Assemblage
$(BINDIR)/kernel/%.o: $(KERNELDIR)/%.asm
	@mkdir -p $(dir $@)
	@echo "[NASM] $<"
	@$(AS) $(ASFLAGS) $< -o $@

$(BINDIR)/os/%.o: $(OSDIR)/%.asm
	@mkdir -p $(dir $@)
	@echo "[NASM] $<"
	@$(AS) $(ASFLAGS) $< -o $@

# Compilation C++
$(BINDIR)/kernel/src/core/%.o: $(KERNELDIR)/src/core/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:K]  $<"
	@$(CXX) $(KERNEL_CORE_CXXFLAGS) -c $< -o $@

$(BINDIR)/kernel/src/arch/%.o: $(KERNELDIR)/src/arch/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:KA] $<"
	@$(CXX) $(KERNEL_ARCH_CXXFLAGS) -c $< -o $@

$(BINDIR)/os/%.o: $(OSDIR)/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:OS] $<"
	@$(CXX) $(OS_CXXFLAGS) -c $< -o $@

# Édition de liens partielle du noyau
KERNEL_PART := $(BINDIR)/kernel.part.o

$(KERNEL_PART): $(KERNEL_ASM_OBJS) $(KERNEL_CXX_OBJS)
	@mkdir -p $(dir $@)
	@echo "[LD -r] $@"
	@$(LD) -r -o $@ $(KERNEL_ASM_OBJS) $(KERNEL_CXX_OBJS)

kernel: $(KERNEL_PART)
	@echo "[OK] Noyau compilé (ARCH=$(ARCH))."
	@# Remarque: avec le name mangling C++, utiliser 'nm' nécessite c++filt si on veut vérifier l'isolation des symboles.

# Édition de liens finale
$(KERNEL_BIN): $(KERNEL_PART) $(OS_ASM_OBJS) $(OS_CXX_OBJS) $(LINKER)
	@echo "[LD]   $@"
	@$(LD) -n -T $(LINKER) -o $@ $(KERNEL_PART) $(OS_ASM_OBJS) $(OS_CXX_OBJS)

# Image ISO
$(ISO): $(KERNEL_BIN) $(GRUBCFG)
	@echo "[ISO]  $@"
	@mkdir -p $(ISOTMP)/boot/grub $(ISODIR)
	@cp $(KERNEL_BIN) $(ISOTMP)/boot/kernel.bin
	@cp $(GRUBCFG) $(ISOTMP)/boot/grub/grub.cfg
	@grub-mkrescue -o $@ $(ISOTMP) >/dev/null 2>&1
	@rm -rf $(ISOTMP)
	@echo "== ISO generee : $@ =="

run: $(ISO)
	env -u GTK_PATH -u GTK_IM_MODULE_FILE $(QEMU) -cdrom $(ISO) -m $(QEMU_MEM) $(QEMU_I2C_OPTS) $(QEMU_CPU_OPTS) $(QEMU_OPTS)

clean:
	rm -rf build
	@echo "== Repertoires generes supprimes =="

re: clean all

help:
	@awk 'BEGIN {FS = ":.*##"} /^[a-zA-Z_-]+:.*##/ {printf "  %-8s %s\n", $$1, $$2}' $(MAKEFILE_LIST)

-include $(DEPS)