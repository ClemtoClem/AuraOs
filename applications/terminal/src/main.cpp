/**
 * @file main.cpp
 * @brief Application Terminal : shell Aura interactif.
 *
 * Bureau : barre d'outils avec libelles. Mobile : icones seules, le terminal
 * occupe tout le reste. Le widget `TerminalView` fait l'edition, la
 * coloration, la completion et l'aide ; l'application relie le tout au
 * service de shell (IPC) : commandes envoyees par morceaux, reponses
 * colorees (erreurs en rouge), ouverture de l'aide demandee par `help()`.
 *
 * Ctrl+Maj+C copie la selection (ou tout), Ctrl+Maj+V colle.
 */

#include "app/widget_application.hpp"

#include "runtime/clipboard.hpp"
#include "runtime/shell_state.hpp"
#include "service/protocol.hpp"
#include "sys/abi.hpp"
#include "ui/terminal_view.hpp"

namespace {

    namespace app = aura::app;
    namespace ui = aura::ui;

    class TerminalApplication final : public app::WidgetApp<16 * 1024> {
    public:
        explicit TerminalApplication(app::Context& context) : WidgetApp(context) {
            m_terminal.SetPrompt("aura> ");
            m_terminal.SetSubmitCallback(&TerminalApplication::OnSubmit, this);
            m_terminal.SetSecretCallback(&TerminalApplication::OnSecret, this);
            m_terminal.SetWrap(true);
            aura::shell::CompletionSources sources;
            sources.symbols = &TerminalApplication::ListSymbols;
            sources.list_directory = &TerminalApplication::ListDirectory;
            sources.context = this;
            m_terminal.SetCompletionSources(sources);
            m_terminal.WriteLine("AuraOS - terminal Aura Shell", ui::TextStyle::Heading);
            m_terminal.WriteLine("help() ou F1 : aide   Tab : completion   run(\"f.aura\") : script",
                                 ui::TextStyle::Dim);
            m_terminal.WriteLine("Haut/Bas : historique   Maj+Entree : nouvelle ligne   Ctrl+C : annuler",
                                 ui::TextStyle::Dim);
            m_terminal.WriteLine("");
            m_terminal.SetFocus(true);
        }

        void OnMessage(const aura::kernel::proc::Message& message) override;

    protected:
        void Build(ui::NodeBuilder& root) override;
        bool OnShortcut(const ui::Event& event) override;

    private:
        static void OnSubmit(void* context, aura::kernel::lib::StringView line) {
            static_cast<TerminalApplication*>(context)->Submit(line);
        }
        static void OnSecret(void* context, aura::kernel::lib::StringView secret, bool cancelled) {
            static_cast<TerminalApplication*>(context)->SendSecret(secret, cancelled);
        }
        static void OnCopy(void* context, ui::Widget&) {
            static_cast<TerminalApplication*>(context)->CopyAll();
        }
        static void OnPaste(void* context, ui::Widget&) {
            static_cast<TerminalApplication*>(context)->Paste();
        }
        static void OnWrap(void* context, ui::Widget&) {
            auto* self = static_cast<TerminalApplication*>(context);
            self->m_terminal.SetWrap(!self->m_terminal.Wrap());
            self->RequestRebuild();
        }
        static void OnClear(void* context, ui::Widget&) {
            auto* self = static_cast<TerminalApplication*>(context);
            self->m_terminal.Clear();
            self->Damage();
        }

        /// Completion : noms publies par la session du shell.
        static void ListSymbols(void* context,
                                void (*add)(void* add_context, aura::kernel::lib::StringView name, int kind),
                                void* add_context) {
            (void)context;
            struct Forward {
                void (*add)(void*, aura::kernel::lib::StringView, int);
                void* context;
            } forward{add, add_context};
            aura::runtime::ShellSymbols::Shared().ForEach(
                [](void* target, aura::kernel::lib::StringView name, aura::runtime::SymbolKind kind) {
                    auto* state = static_cast<Forward*>(target);
                    state->add(state->context, name, static_cast<int>(kind));
                },
                &forward);
        }
        /// Completion : entrees d'un repertoire (appel systeme, pas de VFS direct).
        static bool ListDirectory(void* context, aura::kernel::lib::StringView directory, std::size_t index,
                                  aura::kernel::lib::String& name, bool& is_directory) {
            (void)context;
            aura::kernel::sys::DirectoryRecord record;
            const auto status = aura::kernel::sys::Invoke(
                aura::kernel::sys::Number::DirectoryList,
                aura::kernel::sys::Args::Of(reinterpret_cast<std::uintptr_t>(directory.Data()), directory.Size(),
                                            index, reinterpret_cast<std::uintptr_t>(&record)));
            if (!status.IsOk() || status.value == 0) return false;
            name = aura::kernel::lib::String{aura::kernel::lib::StringView{record.name}};
            is_directory = record.kind == 1;
            return true;
        }

        void Submit(aura::kernel::lib::StringView line);
        void EndOutputLine();
        void SendSecret(aura::kernel::lib::StringView secret, bool cancelled);
        void CopyAll();
        void Paste();

        ui::TerminalView m_terminal;
    };

    void TerminalApplication::Build(ui::NodeBuilder& root) {
        ui::NodeBuilder wrap = Tool(ui::Glyph::Wrap, "Retour ligne", &TerminalApplication::OnWrap, this);
        if (m_terminal.Wrap()) wrap.Primary();
        root.Add(Toolbar().Children({
            Title(Compact() ? "Terminal" : "Terminal Aura").Grow(1),
            Tool(ui::Glyph::Copy, "Copier tout", &TerminalApplication::OnCopy, this),
            Tool(ui::Glyph::Paste, "Coller", &TerminalApplication::OnPaste, this),
            wrap,
            Tool(ui::Glyph::Trash, "Effacer", &TerminalApplication::OnClear, this),
        }));
        root.Add(ui::NodeBuilder(m_terminal, m_ui).Grow(1));
        m_terminal.SetFocus(true);
    }

    void TerminalApplication::Submit(aura::kernel::lib::StringView line) {
        // Commande interactive : le shell pourra demander un mot de passe.
        // Plus longue qu'un message, elle part en morceaux SHELL_PARTIAL.
        std::size_t offset = 0;
        bool sent = true;
        do {
            const std::size_t length = aura::service::NextCommandChunk(line, offset);
            const bool last = offset + length >= line.Size();
            sent = m_context.SendShell(aura::service::MakeCommandPart(line.Sub(offset, length), true, last));
            offset += length;
            if (last || length == 0) break;
        } while (sent);
        if (!sent) {
            m_terminal.WriteLine("terminal : shell indisponible", ui::TextStyle::Error);
            return;
        }
        m_terminal.SetBusy(true);
        Damage();
    }

    void TerminalApplication::EndOutputLine() {
        const std::size_t lines = m_terminal.LineCount();
        if (lines != 0 && !m_terminal.Line(lines - 1).Empty()) m_terminal.Write("\n");
    }

    void TerminalApplication::SendSecret(aura::kernel::lib::StringView secret, bool cancelled) {
        aura::kernel::proc::Message message = aura::service::MakeSecretMessage(secret, cancelled);
        const bool sent = m_context.SendShell(message);
        // La copie locale du message ne survit pas a l'envoi.
        volatile char* text = message.text;
        for (std::size_t index = 0; index < aura::kernel::proc::MESSAGE_TEXT; ++index) text[index] = 0;
        if (!sent) m_terminal.WriteLine("terminal : shell indisponible");
        m_terminal.SetBusy(sent);
        Damage();
    }

    void TerminalApplication::CopyAll() {
        // La selection si elle existe (journal ou saisie), sinon tout.
        aura::kernel::lib::String text;
        if (!m_terminal.CopySelection(text)) m_terminal.CopyText(text);
        aura::runtime::Clipboard::Shared().Set(text.View());
    }

    void TerminalApplication::Paste() {
        const aura::kernel::lib::StringView text = aura::runtime::Clipboard::Shared().Get();
        if (!text.Empty()) m_terminal.AppendInput(text);
        Damage();
    }

    bool TerminalApplication::OnShortcut(const ui::Event& event) {
        if (!event.control || !event.shift) return false;
        if (event.key == static_cast<std::uint32_t>('c')) {
            CopyAll();
            return true;
        }
        if (event.key == static_cast<std::uint32_t>('v')) {
            Paste();
            return true;
        }
        return false;
    }

    void TerminalApplication::OnMessage(const aura::kernel::proc::Message& message) {
        if (message.kind != aura::kernel::proc::MessageKind::Response) return;
        if ((message.b & aura::service::SHELL_SECRET) != 0) {
            // Invite de mot de passe : le texte est l'explication, la ligne
            // de saisie devient masquee.
            m_terminal.Write(aura::kernel::lib::StringView{message.text});
            m_terminal.SetBusy(false);
            m_terminal.BeginSecret("mot de passe> ");
            Damage();
            return;
        }
        if ((message.b & aura::service::SHELL_HELP) != 0) {
            // help() : le navigateur d'aide s'ouvre ; la reponse finale suit.
            m_terminal.OpenHelp(aura::kernel::lib::StringView{message.text});
            Damage();
            return;
        }
        // Reponse ordinaire pendant une invite : le shell a abandonne
        // l'attente (delai depasse) ; la saisie masquee se ferme.
        if (m_terminal.SecretMode()) m_terminal.AbortSecret();
        if ((message.b & aura::service::SHELL_CLEAR) != 0) m_terminal.Clear();
        const bool error = (message.b & aura::service::SHELL_ERROR) != 0;
        m_terminal.Write(aura::kernel::lib::StringView{message.text},
                         error ? ui::TextStyle::Error : ui::TextStyle::Normal);
        if ((message.b & aura::service::SHELL_FINAL) != 0) {
            m_terminal.SetBusy(false);
            EndOutputLine();
        }
        Damage();
    }

} /* namespace */

AURA_APPLICATION(terminal, "Terminal", "Shell Aura : commandes, scripts, copie", "",
                 TerminalApplication);
