#pragma once

/**
 * @file files.hpp
 * @brief Acces aux fichiers de l'editeur : lecture et ecriture completes.
 *
 * Les appels systeme transferent au plus `sys::MAX_IO` octets : un fichier
 * plus grand se lit et s'ecrit par morceaux. L'enregistrement passe par un
 * fichier temporaire renomme ensuite : une ecriture interrompue ne detruit
 * pas la version precedente.
 */

#include <cstddef>
#include <cstdint>

#include "lib/string.hpp"
#include "lib/text.hpp"

namespace aura::editor {

	using aura::kernel::lib::String;
	using aura::kernel::lib::StringView;

	/// Taille maximale d'un fichier ouvert par l'editeur.
	inline constexpr std::size_t MAX_FILE = 8u * 1024u * 1024u;
	/// Longueur maximale d'un chemin.
	inline constexpr std::size_t MAX_PATH = 192;

	using PathText = aura::kernel::lib::BasicText<MAX_PATH>;

	enum class EntryKind : std::uint8_t { Missing, File, Directory };

	[[nodiscard]] EntryKind Stat(StringView path, std::uint64_t* size = nullptr);
	[[nodiscard]] inline bool IsDirectory(StringView path) { return Stat(path) == EntryKind::Directory; }

	/// Lit tout le fichier dans `out`. @returns faux (et `error`) en cas d'echec.
	bool ReadFile(StringView path, String& out, aura::kernel::lib::SmallText& error);
	/// Remplace le contenu du fichier par `data`.
	bool WriteFile(StringView path, StringView data, aura::kernel::lib::SmallText& error);

	/// Entree d'un repertoire. @returns faux a la fin de la liste.
	bool ListEntry(StringView directory, std::size_t index, PathText& name, bool& is_directory);

	// --- Chemins ---
	[[nodiscard]] StringView BaseName(StringView path);
	[[nodiscard]] StringView DirName(StringView path);
	/// Extension sans le point, vide s'il n'y en a pas.
	[[nodiscard]] StringView Extension(StringView path);
	/// `directory/name` (sans double barre).
	void JoinPath(StringView directory, StringView name, PathText& out);
	/// Remplace (ou ajoute) l'extension.
	void WithExtension(StringView path, StringView extension, PathText& out);
	[[nodiscard]] bool EqualsNoCase(StringView left, StringView right);

} /* namespace aura::editor */
