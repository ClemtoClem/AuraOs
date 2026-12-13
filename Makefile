# ============================================================================
# Makefile - Kernel bare-metal cross-architecture C++
#
# Tout ce qui depend de l'architecture est isole dans
# kernel/src/arch/<ARCH>/arch.mk : compilateur, assembleur, drapeaux, script
# d'edition de liens, media d'amorçage et invocation de QEMU. Ce fichier-ci ne
# connaît que la structure du projet.
#
# Les architectures sont découvertes automatiquement : déposer un nouveau
# répertoire kernel/src/arch/<nom>/ contenant un arch.mk suffit a l'ajouter
# partout (construction, execution, tests, aide).
#
#   make                construit toutes les architectures présentes
#   make ARCH=aarch64   construit une seule architecture
#   make run ARCH=...   démarre QEMU sur l'image choisie (ou : make run-aarch64)
#   make test           démarre chaque architecture sans interface et vérifie
#                       que le noyau atteint bien la couche OS
# ============================================================================

# Force Make à utiliser tous les cœurs par défaut pour toutes les cibles
MAKEFLAGS += -j$(shell nproc)

KERNELDIR := kernel
OSDIR     := userland
BUILDDIR  := build
BINDIR    := $(BUILDDIR)/bin
ISODIR    := $(BUILDDIR)/iso
ISOTMP    := $(BUILDDIR)/isotmp
LOGDIR    := $(BUILDDIR)/log
GRUBCFG   := grub.cfg

# ----------------------------------------------------------------------------
# Découverte des architectures
# ----------------------------------------------------------------------------
# Est une architecture tout répertoire de kernel/src/arch/ pourvu d'un arch.mk.
ARCHS := $(sort $(notdir $(patsubst %/arch.mk,%,$(wildcard $(KERNELDIR)/src/arch/*/arch.mk))))

ifeq ($(ARCHS),)
  $(error Aucune architecture trouvée dans $(KERNELDIR)/src/arch/)
endif

# Architecture construite par les cibles qui n'en visent qu'une seule. Par
# défaut celle de l'hote quand elle est supportée : c'est la seule qui puisse
# beneficier de l'accélération matérielle, et celle qu'on teste le plus souvent.
HOST_ARCH := $(shell uname -m)
ARCH ?= $(if $(filter $(HOST_ARCH),$(ARCHS)),$(HOST_ARCH),$(firstword $(ARCHS)))

# Tests noyau embarques (voir kernel/include/test/framework.hpp). TESTS=0 les
# retire de l'image : le corps des tests reste compile, donc verifie par le
# compilateur, mais n'est ni enregistre ni execute.
TESTS ?= 1
KERNEL_ARCH_DIR := $(KERNELDIR)/src/arch/$(ARCH)

ifeq ($(filter $(ARCH),$(ARCHS)),)
  $(error ARCH='$(ARCH)' inconnue. Architectures disponibles : $(ARCHS))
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
# Media d'amorçage
# ----------------------------------------------------------------------------
# Chaque architecture reçoit la main d'une façon qui lui est propre :
#   iso : image ISO amorçable, chargée par GRUB2 (x86_64 / Multiboot2)
#   raw : binaire brut déposé tel quel en RAM par QEMU (aarch64)
#   elf : ELF confie au firmware, qui le relaie (riscv64 / OpenSBI)
# BOOT_ARTIFACT désigne le fichier a produire, QEMU_BOOT la façon de le lancer.
ifeq ($(ARCH_BOOT_MEDIA),iso)
  BOOT_ARTIFACT := $(ISO)
  QEMU_BOOT     := -cdrom $(ISO)
else ifeq ($(ARCH_BOOT_MEDIA),raw)
  BOOT_ARTIFACT := $(KERNEL_IMG)
  QEMU_BOOT     := -kernel $(KERNEL_IMG)
else
  BOOT_ARTIFACT := $(KERNEL_BIN)
  QEMU_BOOT     := -kernel $(KERNEL_BIN)
endif

# ----------------------------------------------------------------------------
# Drapeaux de compilation
# ----------------------------------------------------------------------------
# -ffreestanding : pas de bibliothèque standard, pas d'hypothèse sur main().
# -fno-exceptions / -fno-rtti : le C++ bare-metal ne dispose d'aucun runtime.
# -fcheck-new : sans exceptions, operator new signale l'échec en renvoyant
#               nullptr. Ce drapeau fait verifier ce retour par le compilateur
#               avant qu'il n'appelle le constructeur, ce qui évite d'écrire a
#               l'adresse zero quand la mémoire manque.
# -nostdinc++ : la libstdc++ de l'hôte est compilée pour l'hôte ; le projet
#               fournit ses propres <cstdint>, <cstddef> et <cstdarg> dans
#               kernel/include/std/.
# -Wnull-dereference : Demande au compilateur de détecter les déréférencements
#               de pointeurs nuls via l'analyse de flux (particulièrement utile
#               puisqu'en bare-metal, la page 0 n'est pas toujours protégée).
# -Wcast-align : Avertit si un cast de pointeur augmente les exigences
#               d'alignement (ex. : passer d'un char* à un int*). Très critique si
#               le binaire tournes sur ARM ou RISC-V, où les accès désalignés
#               causent des exceptions matérielles.
# -Wold-style-cast : Interdit les casts à la mode C (ex: (uint32_t*)ptr).
#               En C++, forcer l'usage de reinterpret_cast ou static_cast rend les
#               manipulations mémoire dangereuses beaucoup plus visibles et traçables.
# -Wvla (Variable Length Arrays) : Avertit si le programme déclares un tableau dont
#               la taille est définie à l'exécution (ex: int buffer[size];).
#               En développement kernel, cela peut provoquer des stack overflows
#               silencieux.
CXX_BASE_FLAGS := -std=c++$(ARCH_CXX_VERSION) -ffreestanding -nostdlib -nostdinc++ \
				  -fno-stack-protector -fno-pic -fno-pie \
				  -fno-exceptions -fno-rtti -fno-threadsafe-statics \
				  -fcheck-new \
				  -Wall -Wextra -Wpedantic \
				  -Wshadow -Wcast-align -Wnull-dereference \
				  -Wconversion -Wsign-conversion \
				  -Wold-style-cast -Wvla \
				  -Wdouble-promotion -Wformat=2 \
				  -O2 \
				  -DBAREMETAL -D$(ARCH_DEFINE) -DARCH_NAME=\"$(ARCH)\" \
				  -DKERNEL_TESTS=$(TESTS) \
				  -MMD -MP

# Un seul chemin d'inclusion public : tous les en-têtes s'incluent par leur
# chemin complet ("memory/pma/buddy.hpp"). Ajouter un -I par sous-répertoire
# rendrait ambigus les fichiers homonymes — trois arch/<arch>/paging.hpp, par
# exemple — et ferait dépendre la résolution de l'ordre des -I.
# Le second chemin est la racine des remplaçants de la bibliothèque standard,
# au meme titre que le répertoire C++ d'une chaîne de compilation ordinaire :
# c'est lui qui rend <cstdint>, <bit> ou <type_traits> résolvables sous
# -nostdinc++. Il reste distinct du premier pour qu'aucun en-tête du noyau ne
# puisse être atteint sans son chemin complet.
# -Wlogical-op n'existe que chez GCC ; clang le signale comme option inconnue,
# ce qui noierait les avertissements reels sous une ligne par fichier compile.
CXX_IS_CLANG := $(shell $(CXX) --version 2>/dev/null | grep -ci clang)
ifeq ($(CXX_IS_CLANG),0)
  CXX_BASE_FLAGS += -Wlogical-op
endif

KERNEL_PUBLIC_INCLUDES := -I$(KERNELDIR)/include -I$(KERNELDIR)/include/std -I$(KERNELDIR)/tests

KERNEL_CORE_CXXFLAGS := $(CXX_BASE_FLAGS) $(ARCH_CXXFLAGS) $(KERNEL_PUBLIC_INCLUDES)
KERNEL_ARCH_CXXFLAGS := $(KERNEL_CORE_CXXFLAGS) -I$(KERNEL_ARCH_DIR)/include
OS_CXXFLAGS          := $(CXX_BASE_FLAGS) $(ARCH_CXXFLAGS) -I$(OSDIR)/include \
						-I$(OSDIR)/tests $(KERNEL_PUBLIC_INCLUDES)

ASFLAGS := $(ARCH_ASFLAGS)

# ----------------------------------------------------------------------------
# Sources
# ----------------------------------------------------------------------------
# Seuls les fichiers de l'architecture sélectionnée sont compiles : les autres
# arch/ ne sont jamais vus par le compilateur.
KERNEL_ASM_SRCS := $(shell find $(KERNEL_ARCH_DIR) -name '*.$(ARCH_ASM_EXT)' 2>/dev/null)
# Arborescence commune aux trois couches : include/, src/ et tests/.
# - kernel/src/ contient l'implementation du noyau, kernel/tests/ les cas de
#   test enregistres par REGISTER_TEST ;
# - kernel/src/arch/<arch>/ contient le code et, sous tests/, les cas propres
#   a l'architecture selectionnee ;
# - userland/src/ et userland/tests/ suivent la meme separation.
KERNEL_CORE_SRCS := $(shell find $(KERNELDIR)/src -name '*.cpp' \
								-not -path '$(KERNELDIR)/src/arch/*' 2>/dev/null)
KERNEL_TEST_SRCS := $(shell find $(KERNELDIR)/tests -name '*.cpp' 2>/dev/null)
KERNEL_ARCH_SRCS := $(shell find $(KERNEL_ARCH_DIR) -name '*.cpp' 2>/dev/null)
KERNEL_CXX_SRCS  := $(KERNEL_CORE_SRCS) $(KERNEL_TEST_SRCS) $(KERNEL_ARCH_SRCS)
OS_CORE_SRCS     := $(shell find $(OSDIR)/src -name '*.cpp' 2>/dev/null)
OS_TEST_SRCS     := $(shell find $(OSDIR)/tests -name '*.cpp' 2>/dev/null)
OS_CXX_SRCS      := $(OS_CORE_SRCS) $(OS_TEST_SRCS)

KERNEL_ASM_OBJS := $(patsubst $(KERNELDIR)/%.$(ARCH_ASM_EXT),$(BINDIR)/$(ARCH)/kernel/%.o,$(KERNEL_ASM_SRCS))
KERNEL_CXX_OBJS := $(patsubst $(KERNELDIR)/%.cpp,$(BINDIR)/$(ARCH)/kernel/%.o,$(KERNEL_CXX_SRCS))
OS_CXX_OBJS     := $(patsubst $(OSDIR)/%.cpp,$(BINDIR)/$(ARCH)/userland/%.o,$(OS_CXX_SRCS))

# Polices embarquees (voir userland/include/gfx/font_assets.hpp) : tout fichier
# de police depose dans userland/assets/fonts est inclus tel quel par .incbin,
# sans conversion. La table est regeneree des que la liste change.
FONT_ASSET_DIR   := $(OSDIR)/assets/fonts
FONT_ASSET_FILES := $(sort $(foreach ext,ttf otf ttc psf psf.gz psfu psfu.gz,\
                        $(wildcard $(FONT_ASSET_DIR)/*.$(ext))))
FONT_ASSET_SRC   := $(BINDIR)/$(ARCH)/generated/font_assets.cpp
FONT_ASSET_OBJ   := $(BINDIR)/$(ARCH)/generated/font_assets.o
OS_CXX_OBJS      += $(FONT_ASSET_OBJ)

# Applications independantes : chaque repertoire applications/<nom>/ fournit
# son propre Makefile et une archive statique. Le lien force l'inclusion de
# tous les membres pour conserver les descripteurs de la section user_apps.
APPLICATION_NAMES := $(sort $(notdir $(patsubst %/Makefile,%,$(wildcard applications/*/Makefile))))
APP_LIB_DIR := $(abspath $(BINDIR)/$(ARCH)/apps)
APP_LIBS := $(foreach app,$(APPLICATION_NAMES),$(APP_LIB_DIR)/$(app)/lib$(app).a)
APP_CXXFLAGS := $(CXX_BASE_FLAGS) $(ARCH_CXXFLAGS) \
                -I$(CURDIR)/$(OSDIR)/include \
                -I$(CURDIR)/$(KERNELDIR)/include \
                -I$(CURDIR)/$(KERNELDIR)/include/std \
                -I$(CURDIR)/$(KERNELDIR)/tests

DEPS := $(KERNEL_CXX_OBJS:.o=.d) $(OS_CXX_OBJS:.o=.d)

# ----------------------------------------------------------------------------
# Configuration QEMU
# ----------------------------------------------------------------------------
QEMU := $(ARCH_QEMU)

# Nombre de cœurs émulés, pour `run` comme pour `test`.
#
# Les tests tournent en multi-cœur alors meme que le noyau n'en emploie qu'un :
# c'est ce qui garantit que rien ne suppose en silence l’unicité du processeur.
# La mesure a paye immédiatement — sous OpenSBI avec quatre harts, le firmware
# annonce « Boot HART ID : 3 » et non zero, ce que le stub RISC-V ne prévoyait
# pas ; le noyau ne démarrait pas du tout, et un `-smp 1` l'aurait cache
# jusqu'au jour du portage SMP.
#
# `make CPUS=1` retrouve l'ancien comportement.
CPUS ?= 4
QEMU_SMP := -smp $(CPUS)

, := ,
# Nombre de nœuds NUMA émulés. Un seul par défaut, ce qui est le cas de la
# quasi-totalité des machines réelles ; `make NODES=2` découpe la RAM et les
# cœurs en deux domaines de proximité, seule façon d'exercer le jalon 2 bis.
NODES ?= 1
# Doit correspondre au `-m` des arch.mk : QEMU exige que la somme des banques
# declarees égale la mémoire totale.
NODE_TOTAL_MIB ?= 128

ifneq ($(NODES),1)
NODE_IDS  := $(shell seq 0 $$(( $(NODES) - 1 )))
NODE_MIB  := $(shell expr $(NODE_TOTAL_MIB) / $(NODES))
QEMU_NUMA := $(foreach n,$(NODE_IDS),-object memory-backend-ram$(,)id=numa$(n)$(,)size=$(NODE_MIB)M) \
			 $(foreach n,$(NODE_IDS),-numa node$(,)nodeid=$(n)$(,)memdev=numa$(n))
else
QEMU_NUMA :=
endif

# ----------------------------------------------------------------------------
# Périphériques virtio : un disque et une source d'entropie
# ----------------------------------------------------------------------------
# Les mêmes sur les trois architectures ; seul le transport change, et chaque
# arch.mk le nomme (`virtio-blk-pci` sur PC, `virtio-blk-device` sur `virt`).
#
# Le disque est une image brute d'un mébioctet, dont le premier secteur porte
# une signature que les tests relisent. `make run` la garde d'une session à
# l'autre — c'est un disque —, `make test` la recrée à chaque passage pour que
# les tests partent toujours du même contenu.
DISK_IMG       := $(BUILDDIR)/disk-$(ARCH).img
DISK_SIGNATURE := AURAOS-DISK-v1

define make-disk-image
	@mkdir -p $(dir $(DISK_IMG))
	@rm -f $(DISK_IMG)
	@truncate -s 1M $(DISK_IMG)
	@printf '$(DISK_SIGNATURE)' | dd of=$(DISK_IMG) conv=notrunc status=none
endef

# Controleur graphique et nombre de sorties (voir docs/DISPLAY.md).
GPU     ?= virtio
OUTPUTS ?= 1

QEMU_VIRTIO := $(ARCH_VIRTIO_GLOBALS) $(ARCH_GPU_$(GPU)) $(ARCH_INPUT) \
			   -drive file=$(DISK_IMG),if=none,format=raw,id=disk0 \
			   -device $(ARCH_VIRTIO_BLK),drive=disk0 \
			   -device $(ARCH_VIRTIO_RNG)

# Sortie audio de la session interactive. `none` rend le matériel émulé muet
# mais permet de tester le pilote ; `sdl`, `pa` ou `pipewire` suivent la machine.
AUDIO_BACKEND ?= sdl
ARCH_QEMU_AUDIO ?=
ARCH_QEMU_AUDIO_TEST ?=

# QEMU_OPTS reste surchargeable en ligne de commande pour une session ponctuelle.
QEMU_OPTS ?= $(ARCH_QEMU_MACHINE) $(ARCH_QEMU_DISPLAY) $(ARCH_QEMU_I2C) $(QEMU_VIRTIO) $(ARCH_QEMU_AUDIO)

# L'accélération matérielle n'à de sens que si la machine émulée est celle de
# l’hôte : elle est donc réservée au x86_64 sur un hôte x86_64.
KVM_AVAILABLE := $(shell [ -r /dev/kvm ] && [ -w /dev/kvm ] && echo yes || echo no)
ifeq ($(ARCH)-$(HOST_ARCH)-$(KVM_AVAILABLE),x86_64-x86_64-yes)
  QEMU_CPU_OPTS ?= -enable-kvm -cpu host
else
  QEMU_CPU_OPTS ?=
endif

# --- Démarrage automatise ---
# Le test consiste a démarrer le noyau sans interface et a verifier qu'il
# atteint la dernière étape de kmain : cela couvre d'un coup le chargeur, la
# console, la GDT/les vecteurs, le contrôleur d'interruptions, la MMU et la
# minuterie.
# Marqueur imprime par kmain en fin de sequence. Volontairement mécanique :
# c'est un contrat avec le noyau, pas une phrase destinée au lecteur.
# Il porte une cédille, et c'est un choix : le noyau écrit en français, et ses
# marqueurs aussi. La contrepartie vaut pour les quatre marqueurs ci-dessous
# (BOOT, SMP, NUMA, cœurs en ligne) : chacun doit rester identique, octet pour
# octet, a la chaîne que kmain imprime. Accentuer l'une sans l'autre — ou qu'un
# éditeur réencode l'un des deux fichiers — fait échouer les tests des trois
# architectures sans que rien n'ait change dans le noyau, et le message d'échec
# parle alors de processeurs non reconnus. C'est arrive trois fois ; si un test
# échoué alors que le bilan du noyau est complet, c'est ici et dans main.cpp
# qu'il faut regarder en premier.
TEST_MARKER   := \[BOOT\] amorçage terminé
FAILURE_MARK  := FAILED
# Le noyau annonce les processeurs qu'il a reconnus dans les tables du firmware.
# En exiger exactement $(CPUS) ferme la boucle ouverte par -smp : une detection
# muette, ou un cœur perdu en route, ne passe plus pour un succès.
SMP_MARKER    := \[SMP\] processeurs détectés : $(CPUS) (
NUMA_MARKER   := \[NUMA\] nœuds détectés : $(NODES) (
# Le noyau annonce combien de cœurs sont réellement passés en ligne. Le
# contrôle ferme la dernière boucle du jalon SMP : un cœur secondaire qui
# refuserait de démarrer ne passe plus pour un succès.
ONLINE_MARKER := \[SMP\] cœurs en ligne : $(CPUS)/$(CPUS)
USERLAND_MARKER := \[USERLAND\] amorçage terminé
USERLAND_SOURCES := $(wildcard $(OSDIR)/src/main.cpp)
TEST_TIMEOUT  ?= $(or $(ARCH_TEST_TIMEOUT),30)
TEST_LOG       = $(LOGDIR)/$(ARCH)-serial.log

.PHONY: all world kernel image run test test-all bench bench-all clean re help archs disk-image install \
		$(addprefix run-,$(ARCHS)) $(addprefix test-,$(ARCHS)) \
		$(addprefix build-,$(ARCHS))

# Sans argument, la cible par défaut construit toutes les architectures.
# Mais preciser ARCH= en ligne de commande exprime une intention contraire : on
# ne construit alors que celle-la.
ifeq ($(origin ARCH),command line)
  .DEFAULT_GOAL := all
else
  .DEFAULT_GOAL := world
endif

# ----------------------------------------------------------------------------
# Construction multi-architecture
# ----------------------------------------------------------------------------
# Chaque architecture est construite dans un sous-make : les variables issues
# d'arch.mk sont fixées a l'inclusion et ne peuvent pas changer en cours de route.
world:
	@for arch in $(ARCHS); do \
		echo ""; \
		echo "===== $$arch ====="; \
		$(MAKE) --no-print-directory ARCH=$$arch all || exit 1; \
	 done
	@echo ""
	@echo "== Toutes les architectures sont construites =="
	@$(MAKE) --no-print-directory archs

$(addprefix build-,$(ARCHS)):
	@$(MAKE) --no-print-directory ARCH=$(patsubst build-%,%,$@) all

all: $(BOOT_ARTIFACT)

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
# Le code d'architecture voit en plus ses en-têtes prives (arch/<ARCH>/include).
$(BINDIR)/$(ARCH)/kernel/src/arch/%.o: $(KERNELDIR)/src/arch/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:KA] $<"
	@$(CXX) $(KERNEL_ARCH_CXXFLAGS) -c $< -o $@

$(BINDIR)/$(ARCH)/kernel/%.o: $(KERNELDIR)/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:K]  $<"
	@$(CXX) $(KERNEL_CORE_CXXFLAGS) -c $< -o $@

$(BINDIR)/$(ARCH)/userland/%.o: $(OSDIR)/%.cpp
	@mkdir -p $(dir $@)
	@echo "[CXX:OS] $<"
	@$(CXX) $(OS_CXXFLAGS) -c $< -o $@

# Le source genere n'est reecrit que si son contenu change : l'objet n'est
# recompile que pour une police ajoutee, retiree ou modifiee.
$(FONT_ASSET_SRC): FORCE
	@mkdir -p $(dir $@)
	@sh $(OSDIR)/assets/embed_fonts.sh $@ $(abspath $(FONT_ASSET_FILES))

$(FONT_ASSET_OBJ): $(FONT_ASSET_SRC) $(FONT_ASSET_FILES)
	@echo "[CXX:OS] $<"
	@$(CXX) $(OS_CXXFLAGS) -c $< -o $@

# Chaque application garde son Makefile : la racine ne connait que le contrat
# (ARCH, BUILD, compilateur et drapeaux) et recupere une archive statique.
.PHONY: applications FORCE
applications: $(APP_LIBS)
FORCE:

define APPLICATION_RULE
$(APP_LIB_DIR)/$(1)/lib$(1).a: FORCE
	@$(MAKE) --no-print-directory -C applications/$(1) \
		ARCH=$(ARCH) BUILD=$(APP_LIB_DIR)/$(1) \
		CXX="$(CXX)" AR="ar" \
		CXXFLAGS="$(APP_CXXFLAGS) -I$(CURDIR)/applications/$(1)/include \
		-I$(CURDIR)/applications/$(1)/tests"
endef

$(foreach app,$(APPLICATION_NAMES),$(eval $(call APPLICATION_RULE,$(app))))

# ----------------------------------------------------------------------------
# Édition de liens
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

$(KERNEL_BIN): $(KERNEL_PART) $(OS_CXX_OBJS) $(APP_LIBS) $(LINKER)
	@mkdir -p $(dir $@)
	@echo "[LD]     $@"
	@$(LD) $(ARCH_LDFLAGS) -T $(LINKER) -o $@ $(KERNEL_PART) $(OS_CXX_OBJS) \
		--whole-archive $(APP_LIBS) --no-whole-archive
	$(call ARCH_POSTLINK,$@)

image: $(BOOT_ARTIFACT)

# ----------------------------------------------------------------------------
# Image brute (architectures sans chargeur : QEMU la déposé telle quelle en RAM)
# ----------------------------------------------------------------------------
$(KERNEL_IMG): $(KERNEL_BIN)
	@echo "[IMG]    $@"
	@$(ARCH_OBJCOPY) -O binary $< $@

# ----------------------------------------------------------------------------
# Image ISO amorçable (architectures dotees d'un chargeur GRUB2)
# ----------------------------------------------------------------------------
$(ISO): $(KERNEL_BIN) $(GRUBCFG)
	@echo "[ISO]    $@"
	@mkdir -p $(ISOTMP)/boot/grub $(ISODIR)
	@cp $(KERNEL_BIN) $(ISOTMP)/boot/kernel.bin
	@cp $(GRUBCFG) $(ISOTMP)/boot/grub/grub.cfg
	@grub-mkrescue -o $@ $(ISOTMP) >/dev/null 2>&1
	@rm -rf $(ISOTMP)

# ----------------------------------------------------------------------------
# Execution interactive
# ----------------------------------------------------------------------------
run: $(BOOT_ARTIFACT)
	@if [ ! -f $(DISK_IMG) ]; then $(MAKE) --no-print-directory ARCH=$(ARCH) disk-image; fi
	@echo "== Démarrage de $(ARCH) sous $(QEMU) =="
	env -u GTK_PATH -u GTK_IM_MODULE_FILE \
		$(QEMU) $(QEMU_BOOT) $(QEMU_SMP) $(QEMU_NUMA) $(QEMU_CPU_OPTS) $(QEMU_OPTS)

# Recrée l'image disque vierge, signature comprise.
disk-image:
	$(make-disk-image)
	@echo "[DISK]   $(DISK_IMG)"

# Raccourcis : make run-aarch64, make run-riscv64, ...
$(addprefix run-,$(ARCHS)):
	@$(MAKE) --no-print-directory ARCH=$(patsubst run-%,%,$@) run

# ----------------------------------------------------------------------------
# Demarrage automatise
# ----------------------------------------------------------------------------
test: $(BOOT_ARTIFACT)
	@mkdir -p $(LOGDIR)
	@rm -f $(TEST_LOG)
	$(make-disk-image)
	@printf '[TEST]   %-8s %s cœur(s), %s nœud(s), %ss max... ' '$(ARCH)' '$(CPUS)' '$(NODES)' '$(TEST_TIMEOUT)'
	@timeout $(TEST_TIMEOUT) $(QEMU) $(QEMU_BOOT) $(ARCH_QEMU_MACHINE) $(QEMU_SMP) \
		$(QEMU_NUMA) $(QEMU_VIRTIO) $(ARCH_QEMU_AUDIO_TEST) \
		$(ARCH_QEMU_TEST) -display none -serial file:$(TEST_LOG) \
		>/dev/null 2>&1 || true
	@if ! grep -aq '$(TEST_MARKER)' $(TEST_LOG) 2>/dev/null; then \
		echo "ÉCHEC"; \
		echo "  Le noyau n'a pas atteint la couche OS. Fin du journal :"; \
		sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) 2>/dev/null | tail -20 | sed 's/^/  | /'; \
	echo "  Journal complet : $(TEST_LOG)"; \
	exit 1; \
	 elif grep -aq '$(FAILURE_MARK)' $(TEST_LOG) 2>/dev/null; then \
		echo "ÉCHEC"; \
		echo "  Une étape d'initialisation a échoue :"; \
		sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | grep -a '$(FAILURE_MARK)' | sed 's/^/  | /'; \
	exit 1; \
	elif ! grep -aq '$(SMP_MARKER)' $(TEST_LOG) 2>/dev/null; then \
		echo "ÉCHEC"; \
		echo "  Le noyau n'a pas reconnu les $(CPUS) processeurs émulés :"; \
		sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | grep -a '\[SMP\]' | sed 's/^/  | /'; \
	exit 1; \
	elif ! grep -aq '$(NUMA_MARKER)' $(TEST_LOG) 2>/dev/null; then \
		echo "ÉCHEC"; \
		echo "  Le noyau n'a pas reconnu les $(NODES) nœuds NUMA émulés :"; \
		sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | grep -a '\[NUMA\]' | sed 's/^/  | /'; \
	exit 1; \
	elif ! grep -aq '$(ONLINE_MARKER)' $(TEST_LOG) 2>/dev/null; then \
		echo "ÉCHEC"; \
		echo "  Les $(CPUS) cœurs ne sont pas tous passés en ligne :"; \
		sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | grep -a '\[SMP\]' | sed 's/^/  | /'; \
	exit 1; \
	elif [ -n '$(USERLAND_SOURCES)' ] && ! grep -aq '$(USERLAND_MARKER)' $(TEST_LOG) 2>/dev/null; then \
		echo "ÉCHEC"; \
		echo "  Le userland n'a pas atteint la fin de son amorçage :"; \
		sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | tail -25 | sed 's/^/  | /'; \
	exit 1; \
	else \
		echo "OK"; \
	 fi

# Raccourcis : make test-aarch64, make test-riscv64, ...
$(addprefix test-,$(ARCHS)):
	@$(MAKE) --no-print-directory ARCH=$(patsubst test-%,%,$@) test

# Banc d'essai : le test complet, puis les lignes [BENCH] du journal.
bench: test
	@printf '\n== Benchmarks %s ==\n' '$(ARCH)'
	@grep -a '\[BENCH\]' $(TEST_LOG) | sed 's/.*\[BENCH\]/[BENCH]/' || true

bench-all:
	@failed=""; \
	for arch in $(ARCHS); do \
		echo ""; \
		$(MAKE) --no-print-directory ARCH=$$arch bench || failed="$$failed $$arch"; \
	done; \
	echo ""; \
	if [ -n "$$failed" ]; then \
		echo "== Banc d'essai en échec sur :$$failed =="; \
		exit 1; \
	fi; \
	echo "== Banc d'essai réussi sur les $(words $(ARCHS)) architectures =="

# Chaque architecture est testee, meme si l'une d'elles échoué : le bilan final
# est plus utile qu'un arret au premier probleme.
test-all:
	@failed=""; \
	for arch in $(ARCHS); do \
		$(MAKE) --no-print-directory ARCH=$$arch test || failed="$$failed $$arch"; \
	done; \
	echo ""; \
	if [ -n "$$failed" ]; then \
		echo "== Échec sur :$$failed =="; \
		exit 1; \
	fi; \
	echo "== Les $(words $(ARCHS)) architectures démarrent correctement =="

# ----------------------------------------------------------------------------
# Utilitaires
# ----------------------------------------------------------------------------
# Inventaire de ce qui est construit et de la chaîne utilisée, architecture par
# architecture. Sert aussi de diagnostic quand un compilateur croise manque.
archs:
	@printf '%-10s %-12s %-34s %s\n' ARCH MEDIA COMPILATEUR IMAGE
	@for arch in $(ARCHS); do \
		$(MAKE) --no-print-directory ARCH=$$arch arch-line; \
	 done

arch-line:
	@printf '%-10s %-12s %-34s %s\n' '$(ARCH)' '$(ARCH_BOOT_MEDIA)' \
		'$(if $(ARCH_CXX),$(ARCH_CXX),(introuvable))' \
		'$(if $(wildcard $(BOOT_ARTIFACT)),$(BOOT_ARTIFACT),- non construit -)'

clean:
	rm -rf $(BUILDDIR)
	@echo "== Repertoires généres supprimés =="

re: clean world

# ----------------------------------------------------------------------------
# Installation des dépendances (Linux)
# ----------------------------------------------------------------------------
# Best-effort : détecte la distribution, puis installe les outils nécessaires
# à la construction et au lancement des architectures présentes. Les noms de
# paquets diffèrent d'une distribution à l'autre ; en cas de distribution non
# reconnue, la cible affiche la liste à installer à la main. `sudo` n'est
# employé que si la cible n'est pas déjà lancée en root — on évite ainsi
# `sudo make install` qui laisserait des fichiers de build appartenir à root.
#
# La cible privilégie les GCC croisés quand ils sont empaquetés (Debian,
# Fedora) ; sur Arch et openSUSE, clang + lld + llvm suffisent, le Makefile
# sachant déjà les utiliser comme chaîne croisée universelle (voir arch.mk).
SUDO := $(shell [ "$$(id -u)" -eq 0 ] || echo sudo)

install:
	@echo "== Dépendances de compilation bare-metal =="
	@if [ ! -r /etc/os-release ]; then \
		echo "[ERREUR] /etc/os-release introuvable : distribution inconnue."; \
		echo "         Outils requis :"; \
		echo "           build-essential nasm"; \
		echo "           grub-mkrescue (grub-common + grub-pc-bin + grub-efi-amd64-bin)"; \
		echo "           xorriso mtools"; \
		echo "           qemu-system-x86_64 qemu-system-aarch64 qemu-system-riscv64"; \
		echo "           clang lld llvm (ou GCC croisés aarch64 et riscv64)"; \
		exit 1; \
	fi; \
	. /etc/os-release; \
	echo "  Distribution : $$NAME ($$ID)"; \
	case "$$ID" in \
	  debian|ubuntu|linuxmint|pop|raspbian|kali|neon) \
	    echo "  Gestionnaire : apt-get"; \
	    $(SUDO) apt-get update && \
	    $(SUDO) apt-get install -y \
	      build-essential nasm \
	      grub-pc-bin grub-efi-amd64-bin \
	      xorriso mtools \
	      qemu-system-x86 qemu-system-arm qemu-system-misc \
	      clang lld llvm \
	      gcc-aarch64-linux-gnu g++-aarch64-linux-gnu \
	      gcc-riscv64-linux-gnu g++-riscv64-linux-gnu ;; \
	  fedora|rhel|centos|rocky|almalinux) \
	    echo "  Gestionnaire : dnf"; \
	    $(SUDO) dnf install -y \
	      gcc gcc-c++ make nasm \
	      grub2-tools grub2-tools-extra \
	      grub2-pc-modules grub2-efi-x64-modules \
	      xorriso mtools \
	      qemu-system-x86 qemu-system-aarch64 qemu-system-riscv \
	      clang lld llvm \
	      gcc-aarch64-linux-gnu gcc-c++-aarch64-linux-gnu \
	      gcc-riscv64-linux-gnu gcc-c++-riscv64-linux-gnu ;; \
	  arch|manjaro|endeavouros|garuda) \
	    echo "  Gestionnaire : pacman"; \
	    echo "  (chaîne croisée : clang + lld + llvm, universels)"; \
	    $(SUDO) pacman -S --needed --noconfirm \
	      base-devel nasm \
	      grub xorriso mtools \
	      qemu-system-x86 qemu-system-aarch64 qemu-system-riscv \
	      clang lld llvm ;; \
	  opensuse*|suse|sles) \
	    echo "  Gestionnaire : zypper"; \
	    echo "  (chaîne croisée : clang + lld + llvm, universels)"; \
	    $(SUDO) zypper --non-interactive install \
	      gcc gcc-c++ make nasm \
	      grub2 xorriso mtools \
	      qemu-x86 qemu-arm qemu-riscv \
	      clang lld llvm ;; \
	  *) \
	    echo "[ERREUR] Distribution '$$ID' non reconnue par cette cible."; \
	    echo "         Voir la liste des outils dans 'make help'."; \
	    exit 1 ;; \
	esac
	@echo ""
	@echo "== Installation terminée. Essayez : make =="

help:
	@echo "Installation :"
	@echo "  make install         Installe les dépendances (détecte la distribution Linux)"
	@echo ""
	@echo "Construction :"
	@echo "  make                 Toutes les architectures présentes"
	@echo "  make ARCH=<arch>     Une seule architecture"
	@echo "  make build-<arch>    Idem, en raccourci"
	@echo "  make kernel          Édition de liens partielle du noyau seul"
	@echo "  make TESTS=0         Construit sans les tests noyau embarques"
	@echo "  make CPUS=<n>        Nombre de cœurs émulés (défaut $(CPUS))"
	@echo "  make NODES=<n>       Nombre de nœuds NUMA émulés (défaut $(NODES))"
	@echo "  make ARCH=aarch64 GIC=3   Emule un GICv3 (registres système) au lieu du v2"
	@echo "  make ARCH=riscv64 SV=48   Bâtitt la pagination Sv48 (4 niveaux) au lieu de Sv39"
	@echo ""
	@echo "Exécution :"
	@echo "  make run ARCH=<arch> Démarre QEMU sur l'image choisie (disque virtio conservé)"
	@echo "  make disk-image      Recrée le disque virtio vierge de l'architecture"
	@echo "  make run-<arch>      Idem, en raccourci"
	@echo ""
	@echo "Tests :"
	@echo "  make test ARCH=<arch> Démarre sans interface et vérifie l'amorçage"
	@echo "  make test-<arch>      Idem, en raccourci"
	@echo "  make test-all         Teste toutes les architectures"
	@echo "  make bench            Teste et affiche les mesures [BENCH]"
	@echo "  make bench-all        Banc d'essai sur toutes les architectures"
	@echo ""
	@echo "Divers :"
	@echo "  make archs           Inventaire des architectures et des images"
	@echo "  make clean / re      Nettoyage / reconstruction complète"
	@echo ""
	@echo "Architectures disponibles : $(ARCHS)"
	@echo "Architecture par défaut   : $(ARCH)"

-include $(DEPS)