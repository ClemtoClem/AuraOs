#!/bin/sh
# ============================================================================
# embed_fonts.sh - table des polices embarquees (gfx/font_assets.hpp)
#
#     sh embed_fonts.sh <sortie.cpp> [police...]
#
# Chaque police est incluse telle quelle par `.incbin` : l'assembleur copie
# ses octets dans .rodata, sans tableau C++ geant ni conversion. La sortie
# n'est remplacee que si son contenu change, pour ne pas recompiler a chaque
# construction.
# ============================================================================
set -eu

output="$1"
shift
temporary="$output.tmp"

{
	printf '%s\n' '// Genere par userland/assets/embed_fonts.sh : ne pas modifier.'
	printf '%s\n' '#include "gfx/font_assets.hpp"'
	printf '\n'
	index=0
	for file in "$@"; do
		name=$(basename "$file")
		case "$name" in
			*[!A-Za-z0-9._+-]*)
				echo "embed_fonts : nom de fichier refuse (lettres, chiffres, . _ + - seulement) : $name" >&2
				exit 1
				;;
		esac
		case "$file" in
			*\"*|*\\*)
				echo "embed_fonts : chemin refuse : $file" >&2
				exit 1
				;;
		esac
		printf '%s\n' "__asm__(\".section .rodata\\n.balign 16\\n.global aura_font_asset_$index\\naura_font_asset_$index:\\n.incbin \\\"$file\\\"\\n.global aura_font_asset_${index}_end\\naura_font_asset_${index}_end:\\n.previous\\n\");"
		index=$((index + 1))
	done
	printf '\n%s\n' 'extern "C" {'
	index=0
	for file in "$@"; do
		printf '%s\n' "extern const std::uint8_t aura_font_asset_$index[];"
		printf '%s\n' "extern const std::uint8_t aura_font_asset_${index}_end[];"
		index=$((index + 1))
	done
	printf '%s\n\n' '}'
	printf '%s\n' 'namespace aura::gfx {' '' 'const FontAsset FONT_ASSETS[] = {'
	index=0
	for file in "$@"; do
		name=$(basename "$file")
		printf '%s\n' "    {\"$name\", aura_font_asset_$index, aura_font_asset_${index}_end},"
		index=$((index + 1))
	done
	printf '%s\n' '    {nullptr, nullptr, nullptr},' '};' ''
	printf '%s\n' "const std::size_t FONT_ASSET_COUNT = $index;" '' '} /* namespace aura::gfx */'
} > "$temporary"

if cmp -s "$temporary" "$output" 2>/dev/null; then
	rm -f "$temporary"
else
	mv "$temporary" "$output"
fi
