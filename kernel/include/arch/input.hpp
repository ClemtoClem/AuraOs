#pragma once

/**
 * @brief Contrat des pilotes d'entree propres a une architecture.
 */

namespace arch::Input {

    /// @returns `true` si un clavier ou une souris a ete mis en service.
    [[nodiscard]] bool Initialise();

    [[nodiscard]] const char* Name();

} /* namespace arch::Input */
