# ============================================================================
# Architecture RISC-V 64 bits — machine « virt » de QEMU, sous firmware OpenSBI
# ============================================================================

ARCH_DEFINE    := ARCH_RISCV64
ARCH_SUPPORTED := yes

# --- Jeu d'instructions ---
#   i        entiers de base          m  multiplication et division
#   a        operations atomiques     c  instructions compressees (16 bits)
#   zicsr    acces aux CSR — indispensable a tout code système, et separe du
#            jeu de base depuis la version 2.2 de la specification
#   zifencei fence.i, synchronisation du cache d'instructions
# Le flottant (f/d) est volontairement exclu : le noyau ne sauvegarde pas l'etat
# FPU lors d'un changement de contexte.
ARCH_ISA := rv64imac_zicsr_zifencei

# mcmodel=medany : le code est adressable n'importe ou dans un intervalle de
# +/-2 Gio autour du compteur de programme, sans supposer qu'il reside dans les
# 2 premiers gigaoctets. C'est necessaire ici, le noyau etant charge a
# 0x8020_0000.

# --- Chaine de compilation croisee ---
# On privilegie un GCC croise s'il est installe ; a defaut, Clang fait office de
# compilateur croise universel (il embarque toutes les cibles) avec LLD.
RISCV64_GCC := $(shell command -v riscv64-unknown-elf-g++ || command -v riscv64-elf-g++ \
                    || command -v riscv64-linux-gnu-g++ 2>/dev/null)

ifneq ($(RISCV64_GCC),)
  ARCH_CXX      := $(RISCV64_GCC)
  ARCH_CXX_VERSION := 23
  ARCH_LD       := $(patsubst %g++,%ld,$(RISCV64_GCC))
  ARCH_AS       := $(RISCV64_GCC)
  ARCH_OBJCOPY  := $(patsubst %g++,%objcopy,$(RISCV64_GCC))
  ARCH_CXXFLAGS := -march=$(ARCH_ISA) -mabi=lp64 -mcmodel=medany
else
  ARCH_CXX      := clang++ --target=riscv64-unknown-elf
  ARCH_CXX_VERSION := 23
  ARCH_LD       := ld.lld
  ARCH_AS       := clang --target=riscv64-unknown-elf
  ARCH_OBJCOPY  := $(shell command -v llvm-objcopy || command -v llvm-objcopy-18 \
                        || echo /usr/lib/llvm-18/bin/llvm-objcopy)
  ARCH_CXXFLAGS := -march=$(ARCH_ISA) -mabi=lp64 -mcmodel=medany
endif

# --- Assembleur ---
# Comme sur ARM, on passe par le compilateur, qui preprocesse les .S avant de
# les assembler.
ARCH_ASM_EXT := S
ARCH_ASFLAGS := -c -x assembler-with-cpp -ffreestanding -march=$(ARCH_ISA) -mabi=lp64

# --- Edition de liens ---
ARCH_LDFLAGS := -m elf64lriscv
ARCH_LINKER  := $(KERNEL_ARCH_DIR)/linker.ld

# --- Emulation ---
# QEMU charge d'abord OpenSBI, qui saute ensuite sur notre image a 0x8020_0000.
# Contrairement a AArch64, l'ELF convient : c'est le firmware, et non QEMU, qui
# transmet le Device Tree, ce qu'il fait dans tous les cas.
ARCH_BOOT_MEDIA := elf
# Format de traduction : Sv39 (defaut, obligatoire sur tout RV64) ou Sv48.
# `make ARCH=riscv64 SV=48` batit la variante a quatre niveaux.
SV ?= 39
ifeq ($(SV),48)
  ARCH_CXXFLAGS += -DRISCV_SV48
endif

ARCH_QEMU       := qemu-system-riscv64

# Options communes a `make run` et `make test`. -bios default charge OpenSBI,
# qui saute ensuite sur notre image.
ARCH_QEMU_MACHINE := -machine virt -cpu rv64 -m 128 -bios default
ARCH_QEMU_DISPLAY := -display sdl
# Sortie audio paravirtualisee, commune aux deux machines `virt`. Le
# controleur AC'97 n'existe pas sur ces cibles ; virtio-sound est le chemin
# portable, et il exerce la meme façade que HDA.
ARCH_QEMU_AUDIO   := -audiodev $(AUDIO_BACKEND),id=auraaudio -device virtio-sound-device,audiodev=auraaudio
ARCH_QEMU_AUDIO_TEST := -audiodev none,id=auraaudio -device virtio-sound-device,audiodev=auraaudio
ARCH_QEMU_I2C     :=
# OpenSBI affiche sa propre banniere avant de nous passer la main : le demarrage
# automatise a besoin de plus de temps que sur les autres architectures.
ARCH_QEMU_TEST    := -no-reboot

# Périphériques virtio sur les fenêtres MMIO de la machine `virt`. QEMU les
# présente par défaut en interface legacy (version 1 des registres), que le
# noyau ne prend pas en charge : on exige la version moderne.
ARCH_VIRTIO_BLK     := virtio-blk-device
ARCH_VIRTIO_RNG     := virtio-rng-device
ARCH_VIRTIO_GLOBALS := -global virtio-mmio.force-legacy=false
ARCH_TEST_TIMEOUT := 30

# --- Affichage et entrees virtio ---
# GPU=virtio : sorties Virtual-N qui suivent la fenetre de l'hote (taille,
# redimensionnement, EDID). GPU=vga : carte VGA standard, sortie VGA-1.
# OUTPUTS=n ouvre n sorties (une fenetre chacune) pour le multi-ecran.
# La tablette virtio donne un pointeur absolu : le curseur suit exactement la
# souris de l'hote, sans capture ni acceleration.
ARCH_GPU_virtio = -device virtio-gpu-device,max_outputs=$(OUTPUTS)
ARCH_GPU_vga    = -device virtio-gpu-device,max_outputs=$(OUTPUTS)
ARCH_INPUT      := -device virtio-tablet-device -device virtio-keyboard-device
