# ============================================================================
# Architecture x86_64 — amorcage Multiboot2 sous GRUB2
# ============================================================================

ARCH_DEFINE    := ARCH_X86_64
ARCH_SUPPORTED := yes

# --- Chaine de compilation ---
# Le compilateur natif de l'hote convient : il cible deja x86_64.
ARCH_CXX := g++
ARCH_CXX_VERSION := 23
ARCH_LD  := ld

# --- Assembleur ---
ARCH_AS      := nasm
ARCH_ASM_EXT := asm
ARCH_ASFLAGS := -f elf64

# --- Options de compilation propres a l'architecture ---
#   -mno-red-zone  : la « red zone » de 128 octets sous RSP serait ecrasee par
#                    les interruptions, qui empilent sans la respecter.
#   -mno-sse*/mmx  : le noyau ne sauvegarde pas l'etat SIMD lors d'un changement
#                    de contexte ; le compilateur ne doit donc pas s'en servir.
#   -fno-tree-loop-distribute-patterns : empeche GCC de transformer la boucle
#                    interne de memset/memcpy en un appel a... memset/memcpy.
# Le modele de code par defaut (« small ») convient : l'image est chargee a
# 1 Mio, donc entierement dans les 2 premiers gigaoctets adressables en 32 bits
# signes. -mcmodel=kernel supposerait au contraire un noyau en adressage haut.
ARCH_CXXFLAGS := -m64 -mno-red-zone -mno-sse -mno-sse2 -mno-mmx \
                 -fno-tree-loop-distribute-patterns

# --- Edition de liens ---
#   -n : ne pas aligner les sections sur des pages dans le fichier, GRUB
#        chargeant l'image telle quelle.
#   --no-warn-rwx-segments : une image noyau plate n'a qu'un segment de
#        chargement, forcement RWX ; l'avertissement de ld n'a pas lieu d'etre.
ARCH_LDFLAGS := -m elf_x86_64 -n --no-warn-rwx-segments
ARCH_LINKER  := $(KERNEL_ARCH_DIR)/linker.ld

# --- Emulation ---
# Sur x86_64 le noyau est demarre depuis une image ISO amorcable par GRUB2.
ARCH_BOOT_MEDIA := iso
ARCH_QEMU       := qemu-system-x86_64

# Options communes a `make run` et `make test` : machine et memoire.
ARCH_QEMU_MACHINE := -m 128
# Options propres a la session interactive.
ARCH_QEMU_DISPLAY := -display sdl
# Options propres au demarrage automatise : sans -no-reboot, une triple faute
# relancerait la machine en boucle au lieu de faire echouer le test.
ARCH_QEMU_TEST    := -no-reboot
