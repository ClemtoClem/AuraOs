/**
 * @file main.cpp
 * @brief Enregistrement de l'application Editeur.
 *
 * L'application est decrite dans `editor/app.hpp` : editeur de code (Aura
 * Shell, C, C++, texte) avec coloration syntaxique, arborescence du projet a
 * droite et terminal Aura integre en bas, et traitement de texte (documents
 * `.docdb` mis en page, export PDF).
 */

#include "editor/app.hpp"

AURA_APPLICATION(editor, "Editeur", "Code, scripts et documents mis en page (PDF, .docdb)",
                 "txt,md,aura,ash,sh,c,h,cpp,hpp,cc,cxx,hh,inl,json,conf,log,docdb",
                 aura::editor::EditorApplication);
