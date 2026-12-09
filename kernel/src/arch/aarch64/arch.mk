# ============================================================================
# Architecture AArch64 (ARMv8-A) — machine « virt » de QEMU
# ============================================================================

ARCH_DEFINE    := ARCH_AARCH64
ARCH_SUPPORTED := yes

# --- Chaine de compilation croisee ---
# On privilegie un GCC croise s'il est installe ; a defaut, Clang fait office de
# compilateur croise universel (il embarque toutes les cibles) avec LLD.
AARCH64_GCC := $(shell command -v aarch64-elf-g++ || command -v aarch64-none-elf-g++ \
                    || command -v aarch64-linux-gnu-g++ 2>/dev/null)

ifneq ($(AARCH64_GCC),)
  ARCH_CXX      := $(AARCH64_GCC)
  ARCH_CXX_VERSION := 23
  ARCH_LD       := $(patsubst %g++,%ld,$(AARCH64_GCC))
  ARCH_AS       := $(AARCH64_GCC)
  ARCH_OBJCOPY  := $(patsubst %g++,%objcopy,$(AARCH64_GCC))
  # Le noyau reste en registres generaux : il n'initialise pas FP/SIMD sur tous
# les chemins secondaires. Le userland, lui, peut utiliser FP/SIMD ; son
# contexte est sauvegarde par SwitchContext.
ARCH_KERNEL_CXXFLAGS := -mgeneral-regs-only
ARCH_CXXFLAGS := -mstrict-align -mno-outline-atomics
else
  ARCH_CXX      := clang++ --target=aarch64-none-elf
  ARCH_CXX_VERSION := 23
  ARCH_LD       := ld.lld
  ARCH_AS       := clang --target=aarch64-none-elf
  # L'objcopy de binutils est compile pour l'hote et ne sait pas lire un ELF
  # AArch64 ; celui de LLVM accepte toutes les architectures.
  ARCH_OBJCOPY  := $(shell command -v llvm-objcopy || command -v llvm-objcopy-18 \
                        || echo /usr/lib/llvm-18/bin/llvm-objcopy)
  # -Wno-new-returns-null : sans exceptions, operator new ne peut signaler
  # l'echec qu'en renvoyant nullptr. C'est deliberé, et -fcheck-new fait deja
  # verifier ce retour par le compilateur avant tout appel de constructeur.
  # GCC se contente de -fcheck-new ; clang emet en plus ce diagnostic.
  ARCH_KERNEL_CXXFLAGS := -mgeneral-regs-only
ARCH_CXXFLAGS := -mstrict-align -Wno-new-returns-null
endif

# --- Assembleur ---
# ARM n'a pas d'equivalent de NASM : on passe par le compilateur lui-meme, qui
# preprocesse les .S (d'ou l'extension majuscule) avant de les assembler.
ARCH_ASM_EXT := S
ARCH_ASFLAGS := -c -x assembler-with-cpp -ffreestanding

# --- Edition de liens ---
# -z max-page-size=4096 : sans cela l'editeur de liens aligne les segments sur
# 64 Kio, ce qui ne correspond pas au granule de 4 Kio choisi pour la MMU.
ARCH_LDFLAGS := -m aarch64elf -z max-page-size=4096
ARCH_LINKER  := $(KERNEL_ARCH_DIR)/linker.ld

# --- Emulation ---
# Pas de BIOS ni de GRUB : QEMU charge directement l'image via -kernel. Elle doit
# etre *brute* et porter l'en-tete d'image Linux AArch64 (voir boot/boot.S) :
# devant un ELF, QEMU bascule sur un demarrage « bare metal » et ne transmet
# alors aucun Device Tree.
ARCH_BOOT_MEDIA := raw
ARCH_QEMU       := qemu-system-aarch64

# Version du Generic Interrupt Controller emule. La machine `virt` sait produire
# les deux, et le noyau reconnait celle qu'il trouve : `make ARCH=aarch64 GIC=3`
# exerce le backend a registres systeme, `GIC=2` celui a interface projetee.
GIC ?= 2

# Options communes a `make run` et `make test`.
ARCH_QEMU_MACHINE := -machine virt,gic-version=$(GIC) -cpu cortex-a72 -m 128
# La machine `virt` n'a pas de sortie graphique : la console est le port serie.
ARCH_QEMU_DISPLAY := -display sdl
ARCH_QEMU_I2C     :=
ARCH_QEMU_TEST    := -no-reboot

# Périphériques virtio sur les fenêtres MMIO de la machine `virt`. QEMU les
# présente par défaut en interface legacy (version 1 des registres), que le
# noyau ne prend pas en charge : on exige la version moderne.
ARCH_VIRTIO_BLK     := virtio-blk-device
ARCH_VIRTIO_RNG     := virtio-rng-device
ARCH_VIRTIO_GLOBALS := -global virtio-mmio.force-legacy=false
