# AuraOS — noyau bare-metal cross-architecture

## Description

**AuraOS** est un système d'exploitation cross-architecture. Il vise à fournir une abstraction matérielle propre (HAL) pour supporter plusieurs architectures processeur tout en exposant une API unifiée aux couches supérieures de l'OS.

---

## Sommaire

1. [TODO List](#1-todo-list)
2. [Architecture](#2-architecture)
3. [Bootstrapping (Multiboot2 / GRUB2)](#3-bootstrapping-multiboot2--grub2)
4. [Détail des Architectures et Registres](#4-détail-des-architectures-et-registres)
5. [Description des modules](#5-description-des-modules)
6. [Compilation et exécution](#6-compilation-et-exécution)

---

## 1. TODO List

### Abstraction de base (HAL Commune)
- [ ] Interface `CPU` : `Halt`, `EnableInterrupts`, `DisableInterrupts`.
- [ ] Interface `MMU` : Pagination virtuelle (Map, Unmap, SetFlags).
- [ ] Interface `Thread` : Sauvegarde et restauration de contexte matériel.
- [ ] Interface `Timer` : Enregistrement de callbacks pour le multi-threading préemptif.
- [ ] Interface `Bus/IO` : Abstraction des accès I/O (Ports x86 vs Memory-Mapped ARM).

### Implémentation x86_64
- [ ] En-tête Multiboot2 et stub de démarrage en assembleur 32-bits.
- [ ] Configuration de la Pagination à 4 niveaux (PML4) et passage en Long Mode (64-bits).
- [ ] Global Descriptor Table (GDT) 64-bits.
- [ ] Interrupt Descriptor Table (IDT) 64-bits et Interrupt Service Routines (ISRs).
- [ ] Programmable Interrupt Controller (PIC) / Advanced PIC (APIC).
- [ ] Programmable Interval Timer (PIT) ou HPET.

### Implémentation AArch64 (ARMv8)
- [ ] Stub de démarrage et configuration du niveau d'exception (passage de EL2/EL3 à EL1).
- [ ] Configuration de la MMU ARM et des tables de traduction (TTBR0/TTBR1).
- [ ] Table des vecteurs d'exceptions (VBAR_EL1).
- [ ] Generic Interrupt Controller (GIC v2/v3).
- [ ] Generic Timer ARM.

---

## 2. Architecture

L'architecture du système d'exploitation se sépare en deux parties : le **kernel** et l'**os**.

Le kernel permet de faire la transition entre le matériel et le logiciel en proposant une HAL virtuelle sur laquelle se basent toutes les architectures de processeurs (x86_64, aarch64, risc-v, ...). L'OS (Ring 0 ou Ring 3) utilise ces interfaces abstraites sans se soucier du matériel sous-jacent.

---

## 3. Bootstrapping (Multiboot2 / GRUB2)

Pour que le noyau soit chargé par GRUB2 sur une machine x86, il faut utiliser le standard **Multiboot2**. 

### Le processus de démarrage :
1. **BIOS / UEFI** : Le firmware de la carte mère initialise le matériel de base et charge le bootloader (GRUB2) depuis le disque.
2. **GRUB2** : Il lit le fichier `grub.cfg`, trouve notre fichier `kernel.bin` et le charge en mémoire.
3. **Détection Multiboot2** : GRUB2 scanne les 32768 premiers octets du noyau à la recherche d'un **Magic Number** (`0xE85250D6`). S'il le trouve, il sait comment démarrer le noyau.
4. **État initial** : GRUB passe la main à notre noyau. À ce moment précis, le processeur est en **mode protégé 32-bits**, les interruptions sont désactivées, la pagination est désactivée, et le registre `EAX` contient le Magic Number Multiboot2 (preuve que GRUB a bien fait son travail). `EBX` pointe vers une structure de données (Multiboot Information) contenant la carte de la mémoire (Memory Map).
5. **Le Trampoline (Bootstrap OS)** : Puisque notre noyau est compilé en 64-bits (`x86_64`), le processeur ne peut pas exécuter le code C++ tout de suite. Notre fichier d'entrée en assembleur (`boot.asm`) doit :
   - Créer des tables de pages temporaires (PML4, PDPT, PD) pour mapper le premier Giga-octet de RAM.
   - Activer le PAE (Physical Address Extension) dans `CR4`.
   - Activer le mode 64-bits (Long Mode) dans le registre `EFER`.
   - Activer la pagination dans `CR0`.
   - Charger une GDT 64-bits temporaire.
   - Faire un saut lointain (`jmp far`) pour purger le pipeline et entrer officiellement en 64-bits.
   - Appeler notre fonction C++ `kmain()`.

---

## 4. Détail des Architectures et Registres

### 4.1. Architecture X86_64

#### L'Interrupt Descriptor Table (IDT) - Entrée 64-bits

Chaque entrée de l'IDT (Gate) prend 16 octets pour stocker les adresses de routine sur 64 bits.

| Bits | Description |
| --- | --- |
| 0 - 15 | **Offset Low** : Bits 0-15 de l'adresse de la routine (ISR). |
| 16 - 31 | **Sélecteur** : Sélecteur du segment de code dans la GDT (ex: 0x08). |
| 32 - 34 | **IST** : Interrupt Stack Table offset. Index pour changer de pile (0 si inutilisé). |
| 35 - 39 | **Réservé** : Doit être à 0. |
| 40 - 43 | **Type** : Type de porte (0xE = Interrupt Gate, 0xF = Trap Gate). |
| 44 | **S (Storage)** : 0 pour les portes d'interruption/trap. |
| 45 - 46 | **DPL** : Descriptor Privilege Level (00 = Kernel, 11 = User). |
| 47 | **P (Present)** : Doit être à 1. |
| 48 - 63 | **Offset Mid** : Bits 16-31 de l'adresse de la routine. |
| 64 - 95 | **Offset High** : Bits 32-63 de l'adresse de la routine. |
| 96 - 127 | **Réservé** : Doit être à 0. |

#### Le registre EFER (Extended Feature Enable Register)

Un registre spécifique au modèle (MSR 0xC0000080) vital pour activer le 64-bits.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **SCE** | System Call Extensions : Active les instructions `syscall`/`sysret`. |
| 8 | **LME** | Long Mode Enable : Demande le passage en 64-bits (activé avant la pagination). |
| 10 | **LMA** | Long Mode Active : Le CPU met ce bit à 1 quand le Long Mode est opérationnel. |
| 11 | **NXE** | No-Execute Enable : Active la protection de la mémoire contre l'exécution (bit NX dans les pages). |

#### Le Registre de Contrôle 0 (CR0)

Contrôle les modes de fonctionnement fondamentaux du CPU.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **PE** | Protection Enable : 1 = Mode protégé (32/64 bits), 0 = Mode réel (16 bits). |
| 1 | **MP** | Monitor Coprocessor : Interagit avec l'instruction `WAIT`. |
| 2 | **EM** | Emulation : Définit si le FPU (coprocesseur mathématique) est émulé. |
| 16 | **WP** | Write Protect : Interdit au Ring 0 d'écrire dans des pages en lecture seule (vital pour la sécurité). |
| 31 | **PG** | Paging : 1 = Pagination activée (la MMU traduit les adresses virtuelles en physiques). |

#### Le Registre de Contrôle 3 (CR3)

| Bits | Description |
| --- | --- |
| 0 - 2 | Flags de cache (PWT, PCD). |
| 12 - 51 | **Adresse Physique** de la table PML4 (Page Map Level 4). Le CPU lit ce registre à chaque accès mémoire pour la traduction. |

#### Le Registre RFLAGS

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **CF** | Carry Flag : Retenue mathématique. |
| 6 | **ZF** | Zero Flag : Résultat d'une opération valant zéro. |
| 9 | **IF** | Interrupt Enable Flag : 1 = Le CPU accepte les interruptions masquables (clavier, timer). 0 = Ignorées (`cli`). |
| 12 - 13 | **IOPL** | I/O Privilege Level : Niveau requis pour utiliser les instructions `in`/`out` (0 = Kernel). |

---

### 4.2. Architecture AArch64 (ARMv8)

Contrairement au x86, ARM utilise un modèle d'**Exception Levels (EL)** :
- **EL0** : Applications Utilisateur (Ring 3 x86).
- **EL1** : Noyau OS (Ring 0 x86).
- **EL2** : Hyperviseur.
- **EL3** : Firmware sécurisé (TrustZone).

Notre HAL doit configurer le noyau pour tourner en **EL1**.

#### Registre SCTLR_EL1 (System Control Register)

Contrôle les fonctionnalités architecturales globales au niveau d'exception 1.

| Bit | Nom | Description |
| --- | --- | --- |
| 0 | **M** | MMU Enable : Active la pagination pour EL0/EL1. |
| 1 | **A** | Alignment Check : Génère une exception si un accès mémoire n'est pas aligné. |
| 2 | **C** | Data Cache : Active le cache de données. |
| 12 | **I** | Instruction Cache : Active le cache d'instructions. |
| 25 | **EE** | Exception Endianness : 0 = Little-endian, 1 = Big-endian. |

#### PSTATE (Process State) / SPSR (Saved Program Status Register)

Contient l'état actuel du processeur (équivalent au RFLAGS du x86).

| Bits | Nom | Description |
| --- | --- | --- |
| 0 - 3 | **Mode** | Indique le niveau d'exception actuel (ex: `0b0101` = EL1h). |
| 4 | **nRW** | Execution state : 0 = AArch64, 1 = AArch32. |
| 6 | **F** | FIQ mask : 1 = Désactive les Fast Interrupts. |
| 7 | **I** | IRQ mask : 1 = Désactive les interruptions normales. |
| 8 | **A** | SError mask : 1 = Masque les erreurs asynchrones système. |
| 9 | **D** | Debug mask : 1 = Désactive les exceptions de débogage. |
| 28 - 31 | **NZCV** | Flags arithmétiques : N (Négatif), Z (Zéro), C (Carry), V (Overflow). |

#### VBAR_EL1 (Vector Base Address Register)

Sur ARM, il n'y a pas d'IDT avec des descripteurs complexes. VBAR_EL1 pointe simplement vers l'adresse de base d'une table dans le code source. Chaque type d'exception a un offset fixe (tous les 0x80 octets) depuis cette adresse.

| Bits | Description |
| --- | --- |
| 11 - 63 | **Adresse de base** : Pointeur physique/virtuel vers la table des vecteurs d'exceptions EL1. Les bits 0-10 sont réservés (la table doit être alignée sur 2 Ko). |

#### TCR_EL1 (Translation Control Register)

Configure la structure de la pagination (MMU) sur ARM, qui gère deux espaces simultanés (TTBR0 pour l'espace User, TTBR1 pour l'espace Kernel).

| Bits | Nom | Description |
| --- | --- | --- |
| 0 - 5 | **T0SZ** | Taille de l'espace d'adressage User (TTBR0). Calcule la taille : `2^(64 - T0SZ)`. |
| 14 - 15 | **TG0** | Granularité User : 00 = 4 Ko, 01 = 64 Ko, 10 = 16 Ko. |
| 16 - 21 | **T1SZ** | Taille de l'espace d'adressage Kernel (TTBR1). |
| 30 - 31 | **TG1** | Granularité Kernel : 10 = 4 Ko, 11 = 64 Ko, 01 = 16 Ko. |

---

## 5. Description des modules
*(À documenter au fur et à mesure du développement de la HAL et du VFS)*

## 6. Compilation et exécution
*(Voir le Makefile pour les commandes `make all`, `make run`, `make test`)*