# ============================================================================
# Makefile - Kernel bare-metal cross-architecture C++
#
# Tout ce qui depend de l'architecture est isole dans
# kernel/src/arch/<ARCH>/arch.mk : compilateur, assembleur, drapeaux, script
# d'edition de liens, media d'amorçage et invocation de QEMU. Ce fichier-ci ne
# connait que la structure du projet.
#
# Les architectures sont decouvertes automatiquement : deposer un nouveau
# repertoire kernel/src/arch/<nom>/ contenant un arch.mk suffit a l'ajouter
# partout (construction, execution, tests, aide).
#
#   make                construit toutes les architectures presentes
#   make ARCH=aarch64   construit une seule architecture
#   make run ARCH=...   demarre QEMU sur l'image choisie (ou : make run-aarch64)
#   make test           demarre chaque architecture sans interface et verifie
#                       que le noyau atteint bien la couche OS
# ============================================================================

KERNELDIR := kernel
OSDIR     := userland
BUILDDIR  := build
BINDIR    := $(BUILDDIR)/bin
ISODIR    := $(BUILDDIR)/iso
ISOTMP    := $(BUILDDIR)/isotmp
LOGDIR    := $(BUILDDIR)/log
GRUBCFG   := grub.cfg

# ----------------------------------------------------------------------------
# Decouverte des architectures
# ----------------------------------------------------------------------------
# Est une architecture tout repertoire de kernel/src/arch/ pourvu d'un arch.mk.
ARCHS := $(sort $(notdir $(patsubst %/arch.mk,%,$(wildcard $(KERNELDIR)/src/arch/*/arch.mk))))

ifeq ($(ARCHS),)
  $(error Aucune architecture trouvee dans $(KERNELDIR)/src/arch/)
endif

# Architecture construite par les cibles qui n'en visent qu'une seule. Par
# defaut celle de l'hote quand elle est supportee : c'est la seule qui puisse
# beneficier de l'acceleration materielle, et celle qu'on teste le plus souvent.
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
# Chaque architecture recoit la main d'une facon qui lui est propre :
#   iso : image ISO amorcable, chargee par GRUB2 (x86_64 / Multiboot2)
#   raw : binaire brut depose tel quel en RAM par QEMU (aarch64)
#   elf : ELF confie au firmware, qui le relaie (riscv64 / OpenSBI)
# BOOT_ARTIFACT designe le fichier a produire, QEMU_BOOT la facon de le lancer.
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
# -ffreestanding : pas de bibliotheque standard, pas d'hypothese sur main().
# -fno-exceptions / -fno-rtti : le C++ bare-metal ne dispose d'aucun runtime.
# -fcheck-new : sans exceptions, operator new signale l'echec en renvoyant
#               nullptr. Ce drapeau fait verifier ce retour par le compilateur
#               avant qu'il n'appelle le constructeur, ce qui evite d'ecrire a
#               l'adresse zero quand la memoire manque.
# -nostdinc++ : la libstdc++ de l'hote est compilee pour l'hote ; le projet
#               fournit ses propres <cstdint>, <cstddef> et <cstdarg> dans
#               kernel/include/std/.
# -Wnull-dereference : Demande au compilateur de détecter les déréférencements
#               de pointeurs nuls via l'analyse de flux (particulièrement utile
#               puisqu'en bare-metal, la page 0 n'est pas toujours protégée).
# -Wcast-align : Avertit si un cast de pointeur augmente les exigences
#               d'alignement (ex: passer d'un char* à un int*). Très critique si
#               le binaire tournes sur ARM ou RISC-V, où les accès désalignés
#               causent des exceptions matérielles.
# -Wold-style-cast : Interdit les casts à la mode C (ex: (uint32_t*)ptr).
#               En C++, forcer l'usage de reinterpret_cast ou static_cast rend les
#               manipulations mémoire dangereuses beaucoup plus visibles et traçables.
# -Wvla (Variable Length Arrays) : Avertit si le programme déclares un tableau dont
#               la taille est définie à l'exécution (ex: int buffer[size];).
#               En développement kernel, cela peut provoquer des Stack Overflows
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

# Un seul chemin d'inclusion public : tous les en-tetes s'incluent par leur
# chemin complet ("memory/pma/buddy.hpp"). Ajouter un -I par sous-repertoire
# rendrait ambigus les fichiers homonymes — trois arch/<arch>/paging.hpp, par
# exemple — et ferait dependre la resolution de l'ordre des -I.
# Le second chemin est la racine des remplacants de la bibliotheque standard,
# au meme titre que le repertoire C++ d'une chaine de compilation ordinaire :
# c'est lui qui rend <cstdint>, <bit> ou <type_traits> resolvables sous
# -nostdinc++. Il reste distinct du premier pour qu'aucun en-tete du noyau ne
# puisse etre atteint sans son chemin complet.
# -Wlogical-op n'existe que chez GCC ; clang le signale comme option inconnue,
# ce qui noierait les avertissements reels sous une ligne par fichier compile.
CXX_IS_CLANG := $(shell $(CXX) --version 2>/dev/null | grep -ci clang)
ifeq ($(CXX_IS_CLANG),0)
  CXX_BASE_FLAGS += -Wlogical-op
endif

KERNEL_PUBLIC_INCLUDES := -I$(KERNELDIR)/include -I$(KERNELDIR)/include/std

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
# Tout kernel/src/ hormis les architectures, puis la seule architecture
# selectionnee. Un nouveau sous-repertoire (memory/, test/, ...) est ainsi pris
# en compte sans toucher au Makefile.
KERNEL_CXX_SRCS := $(shell find $(KERNELDIR)/src -name '*.cpp' \
                                -not -path '$(KERNELDIR)/src/arch/*' 2>/dev/null) \
                   $(shell find $(KERNEL_ARCH_DIR) -name '*.cpp' 2>/dev/null)
OS_CXX_SRCS     := $(shell find $(OSDIR) -name '*.cpp' 2>/dev/null)

KERNEL_ASM_OBJS := $(patsubst $(KERNELDIR)/%.$(ARCH_ASM_EXT),$(BINDIR)/$(ARCH)/kernel/%.o,$(KERNEL_ASM_SRCS))
KERNEL_CXX_OBJS := $(patsubst $(KERNELDIR)/%.cpp,$(BINDIR)/$(ARCH)/kernel/%.o,$(KERNEL_CXX_SRCS))
OS_CXX_OBJS     := $(patsubst $(OSDIR)/%.cpp,$(BINDIR)/$(ARCH)/userland/%.o,$(OS_CXX_SRCS))

DEPS := $(KERNEL_CXX_OBJS:.o=.d) $(OS_CXX_OBJS:.o=.d)

# ----------------------------------------------------------------------------
# Configuration QEMU
# ----------------------------------------------------------------------------
QEMU := $(ARCH_QEMU)

# Nombre de cœurs emules, pour `run` comme pour `test`.
#
# Les tests tournent en multi-cœur alors meme que le noyau n'en emploie qu'un :
# c'est ce qui garantit que rien ne suppose en silence l'unicite du processeur.
# La mesure a paye immediatement — sous OpenSBI avec quatre harts, le firmware
# annonce « Boot HART ID : 3 » et non zero, ce que le stub RISC-V ne prevoyait
# pas ; le noyau ne demarrait pas du tout, et un `-smp 1` l'aurait cache
# jusqu'au jour du portage SMP.
#
# `make CPUS=1` retrouve l'ancien comportement.
CPUS ?= 4
QEMU_SMP := -smp $(CPUS)

, := ,
# Nombre de noeuds NUMA emules. Un seul par defaut, ce qui est le cas de la
# quasi-totalite des machines reelles ; `make NODES=2` decoupe la RAM et les
# cœurs en deux domaines de proximite, seule facon d'exercer le jalon 2 bis.
NODES ?= 1
# Doit correspondre au `-m` des arch.mk : QEMU exige que la somme des banques
# declarees egale la memoire totale.
NODE_TOTAL_MIB ?= 128

ifneq ($(NODES),1)
NODE_IDS  := $(shell seq 0 $$(( $(NODES) - 1 )))
NODE_MIB  := $(shell expr $(NODE_TOTAL_MIB) / $(NODES))
QEMU_NUMA := $(foreach n,$(NODE_IDS),-object memory-backend-ram$(,)id=numa$(n)$(,)size=$(NODE_MIB)M) \
             $(foreach n,$(NODE_IDS),-numa node$(,)nodeid=$(n)$(,)memdev=numa$(n))
else
QEMU_NUMA :=
endif

# QEMU_OPTS reste surchargeable en ligne de commande pour une session ponctuelle.
QEMU_OPTS ?= $(ARCH_QEMU_MACHINE) $(ARCH_QEMU_DISPLAY) $(ARCH_QEMU_I2C)

# L'acceleration materielle n'à de sens que si la machine emulee est celle de
# l'hote : elle est donc reservee au x86_64 sur un hote x86_64.
KVM_AVAILABLE := $(shell [ -r /dev/kvm ] && [ -w /dev/kvm ] && echo yes || echo no)
ifeq ($(ARCH)-$(HOST_ARCH)-$(KVM_AVAILABLE),x86_64-x86_64-yes)
  QEMU_CPU_OPTS ?= -enable-kvm -cpu host
else
  QEMU_CPU_OPTS ?=
endif

# --- Demarrage automatise ---
# Le test consiste a demarrer le noyau sans interface et a verifier qu'il
# atteint la derniere etape de kmain : cela couvre d'un coup le chargeur, la
# console, la GDT/les vecteurs, le controleur d'interruptions, la MMU et la
# minuterie.
# Marqueur imprime par kmain en fin de sequence. Volontairement mecanique :
# c'est un contrat avec le noyau, pas une phrase destinee au lecteur.
# Volontairement en ASCII pur, et il doit le rester : ce marqueur est compare
# caractere par caractere a ce que le noyau imprime, et une cedille perdue au
# passage d'un editeur ferait echouer les tests des trois architectures sans que
# rien n'ait change dans le noyau. C'est arrive deux fois.
TEST_MARKER   := \[BOOT\] amorcage termine
FAILURE_MARK  := FAILED
# Le noyau annonce les processeurs qu'il a reconnus dans les tables du firmware.
# En exiger exactement $(CPUS) ferme la boucle ouverte par -smp : une detection
# muette, ou un cœur perdu en route, ne passe plus pour un succes.
SMP_MARKER    := \[SMP\] processeurs detectes : $(CPUS) (
NUMA_MARKER   := \[NUMA\] noeuds detectes : $(NODES) (
# Le noyau annonce combien de cœurs sont réellement passes en ligne. Le
# controle ferme la derniere boucle du jalon SMP : un cœur secondaire qui
# refuserait de demarrer ne passe plus pour un succes.
ONLINE_MARKER := \[SMP\] cœurs en ligne : $(CPUS)/$(CPUS)
TEST_TIMEOUT  ?= $(or $(ARCH_TEST_TIMEOUT),20)
TEST_LOG       = $(LOGDIR)/$(ARCH)-serial.log

.PHONY: all world kernel image run test test-all clean re help archs \
        $(addprefix run-,$(ARCHS)) $(addprefix test-,$(ARCHS)) \
        $(addprefix build-,$(ARCHS))

# Sans argument, la cible par defaut construit *toutes* les architectures.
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
# d'arch.mk sont fixees a l'inclusion et ne peuvent pas changer en cours de route.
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
# Le code d'architecture voit en plus ses en-tetes prives (arch/<ARCH>/include).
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
	$(call ARCH_POSTLINK,$@)

image: $(BOOT_ARTIFACT)

# ----------------------------------------------------------------------------
# Image brute (architectures sans chargeur : QEMU la depose telle quelle en RAM)
# ----------------------------------------------------------------------------
$(KERNEL_IMG): $(KERNEL_BIN)
	@echo "[IMG]    $@"
	@$(ARCH_OBJCOPY) -O binary $< $@

# ----------------------------------------------------------------------------
# Image ISO amorcable (architectures dotees d'un chargeur GRUB2)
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
	@echo "== Demarrage de $(ARCH) sous $(QEMU) =="
	env -u GTK_PATH -u GTK_IM_MODULE_FILE \
	    $(QEMU) $(QEMU_BOOT) $(QEMU_SMP) $(QEMU_NUMA) $(QEMU_CPU_OPTS) $(QEMU_OPTS)

# Raccourcis : make run-aarch64, make run-riscv64, ...
$(addprefix run-,$(ARCHS)):
	@$(MAKE) --no-print-directory ARCH=$(patsubst run-%,%,$@) run

# ----------------------------------------------------------------------------
# Demarrage automatise
# ----------------------------------------------------------------------------
test: $(BOOT_ARTIFACT)
	@mkdir -p $(LOGDIR)
	@rm -f $(TEST_LOG)
	@printf '[TEST]   %-8s %s cœur(s), %s noeud(s), %ss max... ' '$(ARCH)' '$(CPUS)' '$(NODES)' '$(TEST_TIMEOUT)'
	@timeout $(TEST_TIMEOUT) $(QEMU) $(QEMU_BOOT) $(ARCH_QEMU_MACHINE) $(QEMU_SMP) \
	    $(QEMU_NUMA) \
	    $(ARCH_QEMU_TEST) -display none -serial file:$(TEST_LOG) \
	    >/dev/null 2>&1 || true
	@if ! grep -aq '$(TEST_MARKER)' $(TEST_LOG) 2>/dev/null; then \
	    echo "ECHEC"; \
	    echo "  Le noyau n'a pas atteint la couche OS. Fin du journal :"; \
	    sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) 2>/dev/null | tail -20 | sed 's/^/  | /'; \
	    echo "  Journal complet : $(TEST_LOG)"; \
	    exit 1; \
	 elif grep -aq '$(FAILURE_MARK)' $(TEST_LOG) 2>/dev/null; then \
	    echo "ECHEC"; \
	    echo "  Une etape d'initialisation a echoue :"; \
	    sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | grep -a '$(FAILURE_MARK)' | sed 's/^/  | /'; \
	    exit 1; \
	 elif ! grep -aq '$(SMP_MARKER)' $(TEST_LOG) 2>/dev/null; then \
	    echo "ECHEC"; \
	    echo "  Le noyau n'a pas reconnu les $(CPUS) processeurs emules :"; \
	    sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | grep -a '\[SMP\]' | sed 's/^/  | /'; \
	    exit 1; \
	 elif ! grep -aq '$(NUMA_MARKER)' $(TEST_LOG) 2>/dev/null; then \
	    echo "ECHEC"; \
	    echo "  Le noyau n'a pas reconnu les $(NODES) noeuds NUMA emules :"; \
	    sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | grep -a '\[NUMA\]' | sed 's/^/  | /'; \
	    exit 1; \
	 elif ! grep -aq '$(ONLINE_MARKER)' $(TEST_LOG) 2>/dev/null; then \
	    echo "ECHEC"; \
	    echo "  Les $(CPUS) cœurs ne sont pas tous passes en ligne :"; \
	    sed -e 's/\x1b\[[0-9;]*m//g' $(TEST_LOG) | grep -a '\[SMP\]' | sed 's/^/  | /'; \
	    exit 1; \
	 else \
	    echo "OK"; \
	 fi

# Raccourcis : make test-aarch64, make test-riscv64, ...
$(addprefix test-,$(ARCHS)):
	@$(MAKE) --no-print-directory ARCH=$(patsubst test-%,%,$@) test

# Chaque architecture est testee, meme si l'une d'elles echoue : le bilan final
# est plus utile qu'un arret au premier probleme.
test-all:
	@failed=""; \
	 for arch in $(ARCHS); do \
	    $(MAKE) --no-print-directory ARCH=$$arch test || failed="$$failed $$arch"; \
	 done; \
	 echo ""; \
	 if [ -n "$$failed" ]; then \
	    echo "== Echec sur :$$failed =="; \
	    exit 1; \
	 fi; \
	 echo "== Les $(words $(ARCHS)) architectures demarrent correctement =="

# ----------------------------------------------------------------------------
# Utilitaires
# ----------------------------------------------------------------------------
# Inventaire de ce qui est construit et de la chaine utilisee, architecture par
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
	@echo "== Repertoires generes supprimes =="

re: clean world

help:
	@echo "Construction :"
	@echo "  make                 Toutes les architectures presentes"
	@echo "  make ARCH=<arch>     Une seule architecture"
	@echo "  make build-<arch>    Idem, en raccourci"
	@echo "  make kernel          Edition de liens partielle du noyau seul"
	@echo "  make TESTS=0         Construit sans les tests noyau embarques"
	@echo "  make CPUS=<n>        Nombre de cœurs emules (defaut $(CPUS))"
	@echo "  make NODES=<n>       Nombre de noeuds NUMA emules (defaut $(NODES))"
	@echo "  make ARCH=aarch64 GIC=3   Emule un GICv3 (registres systeme) au lieu du v2"
	@echo "  make ARCH=riscv64 SV=48   Batit la pagination Sv48 (4 niveaux) au lieu de Sv39"
	@echo ""
	@echo "Execution :"
	@echo "  make run ARCH=<arch> Demarre QEMU sur l'image choisie"
	@echo "  make run-<arch>      Idem, en raccourci"
	@echo ""
	@echo "Tests :"
	@echo "  make test ARCH=<arch> Demarre sans interface et verifie l'amorçage"
	@echo "  make test-<arch>      Idem, en raccourci"
	@echo "  make test-all         Teste toutes les architectures"
	@echo ""
	@echo "Divers :"
	@echo "  make archs           Inventaire des architectures et des images"
	@echo "  make clean / re      Nettoyage / reconstruction complete"
	@echo ""
	@echo "Architectures disponibles : $(ARCHS)"
	@echo "Architecture par defaut   : $(ARCH)"

-include $(DEPS)
