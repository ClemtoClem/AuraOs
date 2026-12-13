#include "editor/files.hpp"

#include "kernel/memory.hpp"
#include "sys/abi.hpp"

namespace aura::editor {

	namespace sys = aura::kernel::sys;

	namespace {

		constexpr std::size_t CHUNK = static_cast<std::size_t>(sys::MAX_IO);

		[[nodiscard]] std::uintptr_t Address(const void* pointer) { return reinterpret_cast<std::uintptr_t>(pointer); }

		bool Remove(StringView path) {
			return sys::Invoke(sys::Number::FileRemove, sys::Args::Of(Address(path.Data()), path.Size())).IsOk();
		}

		bool WriteAll(StringView path, StringView data) {
			// La creation (a5 = 1) d'un fichier vide se fait aussi par un
			// appel : un fichier de zero octet doit exister apres coup.
			std::size_t offset = 0;
			do {
				const std::size_t length = data.Size() - offset < CHUNK ? data.Size() - offset : CHUNK;
				const auto written =
					sys::Invoke(sys::Number::FileWrite,
								sys::Args::Of(Address(path.Data()), path.Size(), offset,
											  Address(data.Data() + offset), length, offset == 0 ? 1u : 0u));
				if (!written.IsOk()) return false;
				if (length != 0 && written.value <= 0) return false;
				offset += length == 0 ? 0 : static_cast<std::size_t>(written.value);
			} while (offset < data.Size());
			return true;
		}

	} /* namespace */

	EntryKind Stat(StringView path, std::uint64_t* size) {
		if (path.Empty()) return EntryKind::Missing;
		sys::FileStat stat;
		const auto stated =
			sys::Invoke(sys::Number::FileStat, sys::Args::Of(Address(path.Data()), path.Size(), Address(&stat)));
		if (!stated.IsOk()) return EntryKind::Missing;
		if (size != nullptr) *size = stat.size;
		return stat.kind == 1 ? EntryKind::Directory : EntryKind::File;
	}

	bool ReadFile(StringView path, String& out, aura::kernel::lib::SmallText& error) {
		out = String{};
		std::uint64_t size = 0;
		const EntryKind kind = Stat(path, &size);
		if (kind == EntryKind::Missing) {
			error.Assign("fichier introuvable");
			return false;
		}
		if (kind == EntryKind::Directory) {
			error.Assign("c'est un repertoire");
			return false;
		}
		if (size > MAX_FILE) {
			error.Assign("fichier trop grand (8 Mio au plus)");
			return false;
		}
		if (size == 0) return true;
		auto* chunk = static_cast<char*>(malloc(CHUNK));
		if (chunk == nullptr) {
			error.Assign("memoire insuffisante");
			return false;
		}
		out.Reserve(static_cast<std::size_t>(size));
		std::size_t offset = 0;
		bool ok = true;
		while (offset < size) {
			const auto read = sys::Invoke(sys::Number::FileRead,
										  sys::Args::Of(Address(path.Data()), path.Size(), offset, Address(chunk), CHUNK));
			if (!read.IsOk()) {
				ok = false;
				break;
			}
			if (read.value <= 0) break;
			const auto count = static_cast<std::size_t>(read.value);
			out.Append(StringView{chunk, count});
			offset += count;
		}
		free(chunk);
		if (!ok) {
			error.Assign("lecture impossible");
			out = String{};
		}
		return ok;
	}

	bool WriteFile(StringView path, StringView data, aura::kernel::lib::SmallText& error) {
		if (data.Size() > MAX_FILE) {
			error.Assign("contenu trop grand (8 Mio au plus)");
			return false;
		}
		if (Stat(path) == EntryKind::Directory) {
			error.Assign("c'est un repertoire");
			return false;
		}
		PathText temporary;
		temporary.Assign(path);
		temporary.Append(".~enr");
		if (temporary.IsTruncated()) {
			error.Assign("chemin trop long");
			return false;
		}
		(void)Remove(temporary.View());
		if (WriteAll(temporary.View(), data)) {
			(void)Remove(path);
			if (sys::Rename(temporary.CStr(), temporary.Size(), path.Data(), path.Size()).IsOk()) {
				(void)sys::Invoke(sys::Number::FileSync, sys::Args::Of(Address(path.Data()), path.Size()));
				return true;
			}
		}
		// Systeme de fichiers sans renommage (ou plein) : ecriture directe.
		(void)Remove(temporary.View());
		(void)Remove(path);
		if (!WriteAll(path, data)) {
			error.Assign("ecriture impossible");
			return false;
		}
		(void)sys::Invoke(sys::Number::FileSync, sys::Args::Of(Address(path.Data()), path.Size()));
		return true;
	}

	bool ListEntry(StringView directory, std::size_t index, PathText& name, bool& is_directory) {
		sys::DirectoryRecord record;
		const auto status = sys::Invoke(sys::Number::DirectoryList,
										sys::Args::Of(Address(directory.Data()), directory.Size(), index, Address(&record)));
		if (!status.IsOk() || status.value == 0) return false;
		record.name[sizeof(record.name) - 1] = 0;
		name.Assign(StringView{record.name});
		is_directory = record.kind == 1;
		return true;
	}

	StringView BaseName(StringView path) {
		std::size_t start = 0;
		for (std::size_t index = 0; index < path.Size(); ++index) {
			if (path[index] == '/' && index + 1 < path.Size()) start = index + 1;
		}
		StringView name = path.Sub(start, path.Size() - start);
		if (name.Size() > 1 && name[name.Size() - 1] == '/') name = name.Sub(0, name.Size() - 1);
		return name;
	}

	StringView DirName(StringView path) {
		std::size_t end = path.Size();
		while (end > 1 && path[end - 1] == '/') --end;
		while (end > 0 && path[end - 1] != '/') --end;
		while (end > 1 && path[end - 1] == '/') --end;
		if (end == 0) return StringView{"/"};
		return path.Sub(0, end);
	}

	StringView Extension(StringView path) {
		const StringView name = BaseName(path);
		for (std::size_t index = name.Size(); index > 1; --index) {
			if (name[index - 1] == '.') return name.Sub(index, name.Size() - index);
		}
		return StringView{};
	}

	void JoinPath(StringView directory, StringView name, PathText& out) {
		out.Assign(directory);
		if (out.Empty() || out.View()[out.Size() - 1] != '/') out.Append('/');
		out.Append(name);
	}

	void WithExtension(StringView path, StringView extension, PathText& out) {
		const StringView current = Extension(path);
		const std::size_t keep = current.Empty() ? path.Size() : path.Size() - current.Size() - 1;
		out.Assign(path.Sub(0, keep));
		out.Append('.');
		out.Append(extension);
	}

	bool EqualsNoCase(StringView left, StringView right) {
		if (left.Size() != right.Size()) return false;
		for (std::size_t index = 0; index < left.Size(); ++index) {
			char a = left[index];
			char b = right[index];
			if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
			if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
			if (a != b) return false;
		}
		return true;
	}

} /* namespace aura::editor */
