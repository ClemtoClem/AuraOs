#include "acpi.hpp"
#include "arch/x86_64/smp.hpp"
#include "arch/x86_64/multiboot2.hpp"
#include "hal/hal.hpp"
#include "kernel/console.hpp"

namespace HAL {

namespace {

    using namespace x86_64::Multiboot2;

    MemoryType TranslateMemoryType(std::uint32_t multiboot_type) {
        switch (multiboot_type) {
        case MEMORY_AVAILABLE:       return MemoryType::Usable;
        case MEMORY_ACPI_RECLAIMABLE: return MemoryType::AcpiReclaimable;
        case MEMORY_NVS:              return MemoryType::AcpiNvs;
        case MEMORY_BADRAM:           return MemoryType::Defective;
        default:                      return MemoryType::Reserved;
        }
    }

    void ParseMemoryMap(const MemoryMapTag* tag) {
        // La taille d'une entrée est annoncée par le tag lui-même : elle peut
        // croître dans une révision future de la spécification, il ne faut donc
        // jamais avancer de sizeof(MemoryMapEntry).
        const auto* cursor = reinterpret_cast<const std::uint8_t*>(tag->entries);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(tag) + tag->header.size;

        while (cursor + tag->entry_size <= end) {
            const auto* entry = reinterpret_cast<const MemoryMapEntry*>(cursor);

            detail::AddMemoryRegion(entry->base_address, entry->length,
                                    TranslateMemoryType(entry->type));

            cursor += tag->entry_size;
        }
    }

    void ParseFramebuffer(const FramebufferTag* tag) {
        BootInfo& info = detail::MutableBootInfo();

        info.framebuffer = Framebuffer{
            .address = tag->address,
            .width   = tag->width,
            .height  = tag->height,
            .pitch   = tag->pitch,
            .bpp     = tag->bpp,
            // Le type 2 désigne le mode texte VGA, déjà piloté par HAL::Console :
            // seul un framebuffer graphique linéaire nous intéresse ici.
            .valid   = tag->type != 2,
        };
    }

    /**
     * @brief Énumérer les processeurs à partir du RSDP recopié par le chargeur.
     *
     * Le tag 15 (ACPI 2.0 et au-delà) prime sur le tag 14 quand les deux sont
     * présents : lui seul peut désigner des tables au-delà de quatre Gio.
     */
    void ParseAcpi(const Tag* old_rsdp, const Tag* new_rsdp) {
        const Tag* candidates[] = {new_rsdp, old_rsdp};

        for (const Tag* tag : candidates) {
            if (tag == nullptr) {
                continue;
            }

            const auto* acpi = reinterpret_cast<const AcpiTag*>(tag);
            if (x86_64::Acpi::Parse(reinterpret_cast<std::uintptr_t>(acpi->rsdp))) {
                return;
            }
        }
    }

    void ParseMultibootInfo(PhysAddr address) {
        BootInfo& info = detail::MutableBootInfo();
        info.platform_blob = address;

        const auto* header = reinterpret_cast<const InfoHeader*>(address);
        const auto* cursor = reinterpret_cast<const std::uint8_t*>(address) + sizeof(InfoHeader);
        const auto* end    = reinterpret_cast<const std::uint8_t*>(address) + header->total_size;

        // Les deux tags ACPI sont retenus au passage puis traités ensemble : leur
        // ordre d'apparition dans la structure n'est pas normalisé.
        const Tag* old_rsdp = nullptr;
        const Tag* new_rsdp = nullptr;

        while (cursor + sizeof(Tag) <= end) {
            const auto* tag = reinterpret_cast<const Tag*>(cursor);

            if (tag->type == TAG_END) {
                break;
            }

            switch (tag->type) {
            case TAG_COMMAND_LINE:
                info.command_line = reinterpret_cast<const StringTag*>(tag)->string;
                break;

            case TAG_BOOTLOADER_NAME:
                info.bootloader_name = reinterpret_cast<const StringTag*>(tag)->string;
                break;

            case TAG_MEMORY_MAP:
                ParseMemoryMap(reinterpret_cast<const MemoryMapTag*>(tag));
                break;

            case TAG_FRAMEBUFFER:
                ParseFramebuffer(reinterpret_cast<const FramebufferTag*>(tag));
                break;

            case TAG_ACPI_OLD_RSDP:
                old_rsdp = tag;
                break;

            case TAG_ACPI_NEW_RSDP:
                new_rsdp = tag;
                break;

            default:
                break;
            }

            // Chaque tag est aligné sur 8 octets, indépendamment de sa taille réelle.
            cursor += AlignUp(tag->size, 8);
        }

        ParseAcpi(old_rsdp, new_rsdp);
    }

} /* namespace */

bool EarlyInit(std::uint64_t arg0, std::uint64_t arg1) {
    // La console vient en premier : sans elle, aucune erreur détectée ensuite ne
    // serait rapportable.
    // `aura::kernel::Console::Init` et non `HAL::Console::Init` : la première ouvre les
    // périphériques *et* met en service le moteur de terminal, sans lequel
    // l'écran texte ne recevrait rien. Les appeler séparément laisserait une
    // fenêtre où la console existe sans savoir décoder ce qu'on lui donne.
    (void)aura::kernel::Console::Init();
    detail::ResetBootInfo();
    detail::MutableBootInfo().bootloader_name = "GRUB2 (Multiboot2)";

    if (arg0 != BOOT_MAGIC || arg1 == 0) {
        // Le noyau a été chargé par autre chose qu'un chargeur Multiboot2 : la
        // structure pointée par arg1 n'est pas exploitable.
        return false;
    }

    ParseMultibootInfo(arg1);
    detail::MutableBootInfo().boot_protocol_valid = true;

    // Sans table ACPI exploitable, le noyau ne saura rien des autres cœurs :
    // il ne connaît avec certitude que celui qui exécute ce code.
    if (GetBootInfo().processor_count == 0) {
        detail::AddProcessor(CPU::CoreId(), true);
    }

    // La page du trampoline SMP est retirée de la mémoire distribuable. Son
    // adresse est imposée par le matériel — le vecteur d'un SIPI est un numéro
    // de page sur huit bits — et elle tombe en pleine RAM utilisable : sans
    // cette réservation, le gestionnaire physique la distribuerait, et la
    // recopie du trampoline écraserait ce qui s'y trouve. La panne survient
    // alors ailleurs, sans rapport visible avec sa cause.
    detail::AddMemoryRegion(x86_64::Smp::TRAMPOLINE_ADDRESS, 0x1000,
                            MemoryType::Reserved);

    // L'image du noyau est marquée réservée pour que le futur gestionnaire de
    // mémoire physique ne la distribue jamais.
    const BootInfo& info = GetBootInfo();
    detail::AddMemoryRegion(info.kernel_start, info.kernel_end - info.kernel_start,
                            MemoryType::KernelImage);

    return true;
}

} /* namespace HAL */