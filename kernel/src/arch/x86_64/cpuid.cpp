#include "arch/x86_64/cpuid.hpp"

#include "kernel/memory.hpp"

namespace x86_64 {

const char* Cpuid::Name(CpuFeature feature) {
    switch (feature) {
    case CpuFeature::Sse42:        return "sse4.2";
    case CpuFeature::Pclmulqdq:    return "pclmulqdq";
    case CpuFeature::Monitor:      return "monitor";
    case CpuFeature::Aes:          return "aes";
    case CpuFeature::Xsave:        return "xsave";
    case CpuFeature::Rdrand:       return "rdrand";
    case CpuFeature::X2Apic:       return "x2apic";
    case CpuFeature::Tsc_Deadline: return "tsc-deadline";
    case CpuFeature::Tsc:          return "tsc";
    case CpuFeature::Msr:          return "msr";
    case CpuFeature::Apic:         return "apic";
    case CpuFeature::Pat:          return "pat";
    case CpuFeature::Clflush:      return "clflush";
    case CpuFeature::Smep:         return "smep";
    case CpuFeature::Smap:         return "smap";
    case CpuFeature::Invpcid:      return "invpcid";
    case CpuFeature::Nx:           return "nx";
    case CpuFeature::Gigabyte:     return "pages-1g";
    case CpuFeature::InvariantTsc: return "tsc-invariant";
    case CpuFeature::Count:        break;
    }
    return "?";
}

void Cpuid::VendorId(char* buffer) {
    const CpuidRegisters vendor = Query(0);

    // Les douze caractères arrivent dans un ordre qui n'est pas celui des
    // registres : EBX, puis EDX, puis ECX. L'inverser donnerait « GenuntelineI ».
    memcpy(&buffer[0], &vendor.ebx, 4);
    memcpy(&buffer[4], &vendor.edx, 4);
    memcpy(&buffer[8], &vendor.ecx, 4);
    buffer[12] = '\0';
}

bool Cpuid::BrandString(char* buffer) {
    // Les feuilles 0x8000'0002 à 4 portent la chaîne complète : quarante-huit
    // caractères, seize par feuille, quatre registres dans l'ordre naturel.
    if (MaxExtendedLeaf() < 0x8000'0004) {
        VendorId(buffer);
        return false;
    }

    for (std::uint32_t index = 0; index < 3; ++index) {
        const CpuidRegisters chunk = Query(0x8000'0002 + index);

        memcpy(&buffer[index * 16 + 0], &chunk.eax, 4);
        memcpy(&buffer[index * 16 + 4], &chunk.ebx, 4);
        memcpy(&buffer[index * 16 + 8], &chunk.ecx, 4);
        memcpy(&buffer[index * 16 + 12], &chunk.edx, 4);
    }

    buffer[48] = '\0';
    return true;
}

Cpuid::Signature Cpuid::ModelSignature() {
    const std::uint32_t eax = Query(1).eax;

    const std::uint32_t base_family = (eax >> 8) & 0xF;
    const std::uint32_t base_model  = (eax >> 4) & 0xF;

    Signature signature{};
    signature.stepping = eax & 0xF;

    // Les deux extensions ne se recomposent pas de la même façon, et c'est le
    // piège classique : la famille étendue **s'ajoute** à la famille de base,
    // le modèle étendu se **concatène** en poids fort. Confondre les deux décale
    // d'une génération entière de processeurs.
    signature.family = base_family;
    if (base_family == 0xF) {
        signature.family += (eax >> 20) & 0xFF;
    }

    signature.model = base_model;
    if (base_family == 0x6 || base_family == 0xF) {
        signature.model |= ((eax >> 16) & 0xF) << 4;
    }

    return signature;
}

} /* namespace x86_64 */
