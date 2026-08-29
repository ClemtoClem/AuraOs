#include "pic.hpp"

#include "hal/io.hpp"

namespace x86_64::PIC {

namespace {

    constexpr std::uint16_t MASTER_COMMAND = 0x20;
    constexpr std::uint16_t MASTER_DATA    = 0x21;
    constexpr std::uint16_t SLAVE_COMMAND  = 0xA0;
    constexpr std::uint16_t SLAVE_DATA     = 0xA1;

    // Mots d'initialisation (ICW) et de commande (OCW) du 8259A.
    constexpr std::uint8_t ICW1_INIT      = 0x10; // Débuter la séquence d'init
    constexpr std::uint8_t ICW1_ICW4      = 0x01; // ICW4 sera envoyé
    constexpr std::uint8_t ICW4_8086      = 0x01; // Mode 8086/88 (et non MCS-80)
    constexpr std::uint8_t OCW3_READ_ISR  = 0x0B; // Lire l'In-Service Register
    constexpr std::uint8_t COMMAND_EOI    = 0x20; // End Of Interrupt

    /// Ligne du maître sur laquelle l'esclave est chaîné.
    constexpr std::uint8_t CASCADE_IRQ = 2;

    std::uint8_t ReadIsr(std::uint16_t command_port) {
        HAL::IO::PortOut8(command_port, OCW3_READ_ISR);
        return HAL::IO::PortIn8(command_port);
    }

} /* namespace */

void Init(void) {
    // ICW1 : démarrage de la séquence d'initialisation sur les deux contrôleurs.
    HAL::IO::PortOut8(MASTER_COMMAND, ICW1_INIT | ICW1_ICW4);
    HAL::IO::PortWait();
    HAL::IO::PortOut8(SLAVE_COMMAND, ICW1_INIT | ICW1_ICW4);
    HAL::IO::PortWait();

    // ICW2 : nouveau vecteur de base. Sans ce remappage, l'IRQ 0 arriverait sur
    // le vecteur 8, déjà occupé par l'exception #DF.
    HAL::IO::PortOut8(MASTER_DATA, VECTOR_BASE);
    HAL::IO::PortWait();
    HAL::IO::PortOut8(SLAVE_DATA, VECTOR_BASE + 8);
    HAL::IO::PortWait();

    // ICW3 : topologie du chaînage maître/esclave.
    HAL::IO::PortOut8(MASTER_DATA, 1u << CASCADE_IRQ);
    HAL::IO::PortWait();
    HAL::IO::PortOut8(SLAVE_DATA, CASCADE_IRQ);
    HAL::IO::PortWait();

    // ICW4 : mode 8086.
    HAL::IO::PortOut8(MASTER_DATA, ICW4_8086);
    HAL::IO::PortWait();
    HAL::IO::PortOut8(SLAVE_DATA, ICW4_8086);
    HAL::IO::PortWait();

    // Toutes les lignes masquées : chaque pilote démasquera la sienne.
    HAL::IO::PortOut8(MASTER_DATA, 0xFF);
    HAL::IO::PortOut8(SLAVE_DATA, 0xFF);
}

void Mask(std::uint8_t irq) {
    if (irq >= IRQ_COUNT) {
        return;
    }

    const std::uint16_t port = (irq < 8) ? MASTER_DATA : SLAVE_DATA;
    const std::uint8_t  bit  = static_cast<std::uint8_t>(1u << (irq & 7u));

    HAL::IO::PortOut8(port, static_cast<std::uint8_t>(HAL::IO::PortIn8(port) | bit));
}

void Unmask(std::uint8_t irq) {
    if (irq >= IRQ_COUNT) {
        return;
    }

    const std::uint16_t port = (irq < 8) ? MASTER_DATA : SLAVE_DATA;
    const std::uint8_t  bit  = static_cast<std::uint8_t>(1u << (irq & 7u));

    HAL::IO::PortOut8(port, static_cast<std::uint8_t>(HAL::IO::PortIn8(port) & ~bit));

    // Démasquer une ligne de l'esclave n'a aucun effet tant que la ligne de
    // cascade du maître reste masquée.
    if (irq >= 8) {
        HAL::IO::PortOut8(
            MASTER_DATA,
            static_cast<std::uint8_t>(HAL::IO::PortIn8(MASTER_DATA) & ~(1u << CASCADE_IRQ)));
    }
}

void EndOfInterrupt(std::uint8_t irq) {
    if (irq >= IRQ_COUNT) {
        return;
    }

    // Une IRQ de l'esclave a été acquittée par les deux contrôleurs : l'EOI doit
    // donc être envoyé à l'esclave *puis* au maître.
    if (irq >= 8) {
        HAL::IO::PortOut8(SLAVE_COMMAND, COMMAND_EOI);
    }
    HAL::IO::PortOut8(MASTER_COMMAND, COMMAND_EOI);
}

bool IsSpurious(std::uint8_t irq) {
    // Seules les lignes 7 et 15 peuvent produire une interruption fantôme, quand
    // un pic de bruit électrique retombe avant l'acquittement : l'ISR du
    // contrôleur reste alors vide.
    if (irq == 7) {
        return (ReadIsr(MASTER_COMMAND) & (1u << 7)) == 0;
    }
    if (irq == 15) {
        if ((ReadIsr(SLAVE_COMMAND) & (1u << 7)) != 0) {
            return false;
        }
        // Le maître, lui, a bien vu l'interruption : il faut l'acquitter seul.
        HAL::IO::PortOut8(MASTER_COMMAND, COMMAND_EOI);
        return true;
    }
    return false;
}

void Disable(void) {
    HAL::IO::PortOut8(MASTER_DATA, 0xFF);
    HAL::IO::PortOut8(SLAVE_DATA, 0xFF);
}

} /* namespace x86_64::PIC */
