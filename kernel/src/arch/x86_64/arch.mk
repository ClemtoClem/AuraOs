# ============================================================================
# Architecture x86_64 — amorçage Multiboot2 sous GRUB2
# ============================================================================

ARCH_DEFINE    := ARCH_X86_64
ARCH_SUPPORTED := yes

# --- Chaîne de compilation ---
# Le compilateur natif de l'hôte convient : il cible deja x86_64.
ARCH_CXX := g++
ARCH_CXX_VERSION := 23
ARCH_LD  := ld

# --- Assembleur ---
ARCH_AS      := nasm
ARCH_ASM_EXT := asm
ARCH_ASFLAGS := -f elf64

# --- Options de compilation propres a l'architecture ---
#   -mno-red-zone  : la « red zone » de 128 octets sous RSP serait écrasée par
#                    les interruptions, qui empilent sans la respecter.
#   -mno-sse*/mmx  : le noyau ne sauvegarde pas l'état SIMD lors d'un changement
#                    de contexte ; le compilateur ne doit donc pas s'en servir.
#   -fno-tree-loop-distribute-patterns : empêche GCC de transformer la boucle
#                    interne de memset/memcpy en un appel a... memset/memcpy.
# Le modèle de code par défaut (« small ») convient : l'image est chargee a
# 1 Mio, donc entièrement dans les 2 premiers gigaoctets adressables en 32 bits
# signes. -mcmodel=kernel supposerait au contraire un noyau en adressage haut.
ARCH_CXXFLAGS := -m64 -mno-red-zone -mno-sse -mno-sse2 -mno-mmx \
                 -fno-tree-loop-distribute-patterns

# --- Edition de liens ---
#   -n : ne pas aligner les sections sur des pages dans le fichier, GRUB
#        chargeant l'image telle quelle.
#   --no-warn-rwx-segments : une image noyau plate n'a qu'un segment de
#        chargement, forcement RWX ; l'avertissement de ld n'a pas lieu d'être.
ARCH_LDFLAGS := -m elf_x86_64 -n --no-warn-rwx-segments
ARCH_LINKER  := $(KERNEL_ARCH_DIR)/linker.ld

# --- Emulation ---
# Sur x86_64 le noyau est démarre depuis une image ISO amorçable par GRUB2.
ARCH_BOOT_MEDIA := iso
ARCH_QEMU       := qemu-system-x86_64

# Options communes a `make run` et `make test` : machine et mémoire.
# Le modèle de processeur par défaut de QEMU (`qemu64`) est volontairement
# ancien : il n'annonce pas le SSE 4.2, que tout x86_64 reel possède depuis
# 2008. Sans lui, le CRC-32C retomberait sur sa table logicielle et le chemin
# materiel ne serait jamais exerce par les tests.
ARCH_QEMU_MACHINE := -m 128 #  -cpu qemu64,+sse4.2
# Options propres à la session interactive.
ARCH_QEMU_DISPLAY := -display sdl
ARCH_QEMU_AUDIO   = -audiodev $(AUDIO_BACKEND),id=auraaudio -device AC97,audiodev=auraaudio
ARCH_QEMU_AUDIO_TEST := -audiodev none,id=auraaudio -device AC97,audiodev=auraaudio
ARCH_QEMU_I2C     := -device i2c-echo,address=0x48
# Options propres au démarrage automatise : sans -no-reboot, une triple faute
# relancerait la machine en boucle au lieu de faire échouer le test.
ARCH_QEMU_TEST    := -no-reboot

# Périphériques virtio sur le bus PCI. QEMU les expose en fonctions
# « transitionnelles » : le pilote n'en emploie que l'interface moderne.
ARCH_VIRTIO_BLK     := virtio-blk-pci
ARCH_VIRTIO_RNG     := virtio-rng-pci
ARCH_VIRTIO_GLOBALS :=

# --- Contrôle apres edition de liens ---
# GRUB ne cherche l'en-tête Multiboot2 que dans les 32768 premiers octets de
# l'image. Il suffit d'un objet sur-aligne — un `alignas` de 128 Kio sur un
# tableau statique, par exemple — pour que l'éditeur de liens remonte
# l'alignement du segment ELF et repousse l'en-tête au-delà : la machine ne
# démarre alors plus du tout, sans le moindre message a l'écran. Le contrôle
# coûte quelques millisecondes et transforme une panne muette en erreur claire.
define ARCH_POSTLINK
	@head -c 32768 $(1) | od -An -tx4 -v | grep -q 'e85250d6' || { \
	    echo "[ERREUR] en-tête Multiboot2 absent des 32768 premiers octets de $(1)."; \
	    echo "         GRUB ne trouvera pas le noyau et la machine restera muette."; \
	    echo "         Cause habituelle : un objet sur-aligne a décale le segment ELF."; \
	    echo "         Verifier avec : readelf -lW $(1)"; \
	    exit 1; \
	}
endef

# --- Affichage et entrees virtio ---
# GPU=virtio : sorties Virtual-N qui suivent la fenetre de l'hote (taille,
# redimensionnement, EDID). GPU=vga : carte VGA standard, sortie VGA-1.
# OUTPUTS=n ouvre n sorties (une fenetre chacune) pour le multi-ecran.
# La tablette virtio donne un pointeur absolu : le curseur suit exactement la
# souris de l'hote, sans capture ni acceleration.
ARCH_GPU_virtio = -vga virtio -global virtio-vga.max_outputs=$(OUTPUTS)
ARCH_GPU_vga    = -vga std
ARCH_INPUT      := -device virtio-tablet-pci
