// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
#include "Save.h"

#include <cstdio>
#include <cstring>

#include <algorithm>
#include <cctype>

#include "lz4.h"
#include "miniz.h"

#include <fstream>
#include <map>
#include <stdexcept>
#ifdef _WIN32
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#endif

namespace ess
{
	std::vector<std::uint8_t> BuildBodySF(const SaveFile& a_save);  // SaveSF.cpp
	std::vector<std::uint8_t> BuildFNV(const SaveFile& a_save);     // SaveFNV.cpp

	const char* ChangeFormTypeName(std::uint8_t a_code, bool a_fo4)
	{
		if (a_fo4) {
			// as Skyrim's up to IDLM (27); no NOTE, so the rest move down one, then INNR (49)
			static const char* fo4[] = { "ECZN", "CLAS", "FACT", "PACK", "NAVM", "WOOP", "MGEF", "SMQN", "SCEN", "LCTN", "RELA", "PHZD", "PBAR",
				"PCON", "FLST", "LVLN", "LVLI", "LVSP", "PARW", "ENCH", "????", "INNR" };
			if (a_code >= 28 && a_code < 28 + std::size(fo4)) {
				return fo4[a_code - 28];
			}
		}
		static const char* names[] = {
			"REFR", "ACHR", "PMIS", "PGRE", "PBEA", "PFLA", "CELL", "INFO", "QUST", "NPC_", "ACTI", "TACT", "ARMO", "BOOK", "CONT", "DOOR",
			"INGR", "LIGH", "MISC", "APPA", "STAT", "MSTT", "FURN", "WEAP", "AMMO", "KEYM", "ALCH", "IDLM", "NOTE", "ECZN", "CLAS", "FACT",
			"PACK", "NAVM", "WOOP", "MGEF", "SMQN", "SCEN", "LCTN", "RELA", "PHZD", "PBAR", "PCON", "FLST", "LVLN", "LVLI", "LVSP", "PARW", "ENCH"
		};
		if (a_code < std::size(names)) {
			return names[a_code];
		}
		return a_code == 63 ? "LAND" : "????";
	}

	// ---- compression -------------------------------------------------------------------

	std::vector<std::uint8_t> DecompressLZ4(const std::uint8_t* a_src, std::size_t a_srcLen, std::size_t a_dstLen)
	{
		std::vector<std::uint8_t> out(a_dstLen);
		const int n = LZ4_decompress_safe(reinterpret_cast<const char*>(a_src), reinterpret_cast<char*>(out.data()),
			static_cast<int>(a_srcLen), static_cast<int>(a_dstLen));
		if (n < 0 || static_cast<std::size_t>(n) != a_dstLen) {
			throw std::runtime_error("LZ4 decompression failed (save is damaged or not a Skyrim SE save)");
		}
		return out;
	}

	std::vector<std::uint8_t> CompressLZ4(const std::vector<std::uint8_t>& a_src)
	{
		std::vector<std::uint8_t> out(LZ4_compressBound(static_cast<int>(a_src.size())));
		const int n = LZ4_compress_default(reinterpret_cast<const char*>(a_src.data()), reinterpret_cast<char*>(out.data()),
			static_cast<int>(a_src.size()), static_cast<int>(out.size()));
		if (n <= 0) {
			throw std::runtime_error("LZ4 compression failed");
		}
		out.resize(n);
		return out;
	}

	std::vector<std::uint8_t> DecompressZlib(const std::uint8_t* a_src, std::size_t a_srcLen, std::size_t a_dstLen)
	{
		std::vector<std::uint8_t> out(a_dstLen);
		mz_ulong                  len = static_cast<mz_ulong>(a_dstLen);
		if (mz_uncompress(out.data(), &len, a_src, static_cast<mz_ulong>(a_srcLen)) != MZ_OK || len != a_dstLen) {
			throw std::runtime_error("zlib decompression failed");
		}
		return out;
	}

	std::vector<std::uint8_t> CompressZlib(const std::vector<std::uint8_t>& a_src)
	{
		mz_ulong                  len = mz_compressBound(static_cast<mz_ulong>(a_src.size()));
		std::vector<std::uint8_t> out(len);
		if (mz_compress(out.data(), &len, a_src.data(), static_cast<mz_ulong>(a_src.size())) != MZ_OK) {
			throw std::runtime_error("zlib compression failed");
		}
		out.resize(len);
		return out;
	}

	// ---- header -------------------------------------------------------------------------

	void Header::read(Reader& r)
	{
		const std::string head(reinterpret_cast<const char*>(r.here()), std::min<std::size_t>(13, r.remaining()));
		if (head.rfind("TESV_SAVEGAME", 0) == 0) {
			magic = "TESV_SAVEGAME";
		} else if (head.rfind("FO4_SAVEGAME", 0) == 0) {
			magic = "FO4_SAVEGAME";
		} else if (head.rfind("SFS_SAVEGAME", 0) == 0) {
			magic = "SFS_SAVEGAME";
		} else {
			throw FormatError("not a Skyrim, Fallout 4 or Starfield save (bad magic)", 0);
		}
		r.seek(r.pos() + magic.size());
		const auto headerSize = r.u32();
		const auto start = r.pos();
		version = r.u32();
		if (isSF()) {
			// Starfield (exe 1.16.244 0x14182fd70): engine version, u8 save version, no screenshot
			sfSaveVersion = r.u8();
			saveNumber = r.u32();
			playerName = r.wstring();
			playerLevel = r.u32();
			location = r.wstring();
			gameDate = r.wstring();
			race = r.wstring();
			sex = r.u16();
			currentXP = r.f32();
			neededXP = r.f32();
			fileTime = r.u64();
			if (r.pos() - start > headerSize) {
				throw FormatError("header size mismatch", r.pos());
			}
			sfRest = r.bytes(headerSize - (r.pos() - start));
			shotWidth = shotHeight = 0;
			compression = Compression::kNone;
			return;
		}
		if (isFO4() ? version < 11 : (version < 8 || (version > 9 && version < 12))) {
			throw FormatError("unsupported save version " + std::to_string(version), magic.size() + 4);
		}
		saveNumber = r.u32();
		playerName = r.wstring();
		playerLevel = r.u32();
		location = r.wstring();
		gameDate = r.wstring();
		race = r.wstring();
		sex = r.u16();
		currentXP = r.f32();
		neededXP = r.f32();
		fileTime = r.u64();
		shotWidth = r.u32();
		shotHeight = r.u32();
		// Legendary Edition and Fallout 4: no compression field, never compressed (LE: RGB screenshot)
		compression = hasCompressionField() ? static_cast<Compression>(r.u16()) : Compression::kNone;
		if (r.pos() - start != headerSize) {
			throw FormatError("header size mismatch", r.pos());
		}
		screenshot = r.bytes(static_cast<std::size_t>(shotWidth) * shotHeight * (isLE() ? 3 : 4));
	}

	std::uint32_t Header::partialSize() const
	{
		if (isFNV()) {
			return static_cast<std::uint32_t>(fnvRaw.size());
		}
		if (isSF()) {
			return static_cast<std::uint32_t>(4 + 1 + 4 + (2 + playerName.size()) + 4 + (2 + location.size()) + (2 + gameDate.size()) + (2 + race.size()) +
											  2 + 4 + 4 + 8 + sfRest.size());
		}
		return static_cast<std::uint32_t>(4 + 4 + (2 + playerName.size()) + 4 + (2 + location.size()) + (2 + gameDate.size()) +
										  (2 + race.size()) + 2 + 4 + 4 + 8 + 4 + 4 + (hasCompressionField() ? 2 : 0));
	}

	std::uint32_t Header::totalSize() const
	{
		return static_cast<std::uint32_t>(magic.size() + 4 + partialSize() + screenshot.size());
	}

	void Header::write(Writer& w) const
	{
		w.raw(magic.data(), magic.size());
		w.u32(partialSize());
		if (isFNV()) {
			w.bytes(fnvRaw);
			w.bytes(screenshot);
			return;
		}
		w.u32(version);
		if (isSF()) {
			w.u8(sfSaveVersion);
		}
		w.u32(saveNumber);
		w.wstring(playerName);
		w.u32(playerLevel);
		w.wstring(location);
		w.wstring(gameDate);
		w.wstring(race);
		w.u16(sex);
		w.f32(currentXP);
		w.f32(neededXP);
		w.u64(fileTime);
		if (isSF()) {
			w.bytes(sfRest);
			return;
		}
		w.u32(shotWidth);
		w.u32(shotHeight);
		if (hasCompressionField()) {
			w.u16(static_cast<std::uint16_t>(compression));
		}
		w.bytes(screenshot);
	}

	// ---- body ---------------------------------------------------------------------------

	namespace
	{
		std::vector<std::uint8_t> ReadFile(const std::filesystem::path& a_path)
		{
			std::ifstream f(a_path, std::ios::binary);
			if (!f) {
				throw std::runtime_error("cannot open " + a_path.string());
			}
			f.seekg(0, std::ios::end);
			const auto n = static_cast<std::size_t>(f.tellg());
			f.seekg(0);
			std::vector<std::uint8_t> v(n);
			f.read(reinterpret_cast<char*>(v.data()), static_cast<std::streamsize>(n));
			return v;
		}

		void WriteFile(const std::filesystem::path& a_path, const std::vector<std::uint8_t>& a_data)
		{
			std::ofstream f(a_path, std::ios::binary | std::ios::trunc);
			if (!f) {
				std::string why;
#ifdef _WIN32
				// v102: say why Windows refused (a player saw only "cannot write"): open it again the same way and ask
				const HANDLE h = CreateFileW(a_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
				const DWORD  err = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
				if (h != INVALID_HANDLE_VALUE) {
					CloseHandle(h);
					DeleteFileW(a_path.c_str());
				}
				if (err) {
					char  buf[512] = {};
					DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, err, MAKELANGID(LANG_ENGLISH, SUBLANG_DEFAULT), buf, sizeof(buf), nullptr);
					while (n && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == ' ' || buf[n - 1] == '.')) {
						buf[--n] = 0;
					}
					why = " (Windows: " + std::string(buf) + ", error " + std::to_string(err) + ")";
					// Controlled folder access answers "file not found" (2), not "access denied": seen 11 Dec 2026, its Protection
					// history listing "Protected folder access blocked" at each failed save
					if (err == ERROR_ACCESS_DENIED || err == ERROR_FILE_NOT_FOUND) {
						why += ". Most likely Windows Security's Controlled folder access (or another antivirus) blocked ReSaver++ from writing "
						       "in Documents: Windows Security > Protection history then lists \"Protected folder access blocked\". Allow ReSaverPP.exe there (Windows Security > Virus & "
						       "threat protection > Ransomware protection > Allow an app through Controlled folder access), then save again";
					}
				}
#endif
				throw std::runtime_error("cannot write " + a_path.string() + why);
			}
			f.write(reinterpret_cast<const char*>(a_data.data()), static_cast<std::streamsize>(a_data.size()));
			if (!f) {
				throw std::runtime_error("write failed: " + a_path.string());
			}
		}

		std::string Fmt2(const char* a_f, std::size_t a_v)
		{
			char b[64];
			std::snprintf(b, sizeof(b), a_f, a_v);
			return b;
		}

		struct Widths
		{
			bool le = false, str16 = false, fo4 = false;
			void apply(Reader& r) const
			{
				r.le = le;
				r.str16 = str16;
				r.id32 = le;
				r.fo4 = fo4;
			}
			void apply(Writer& w) const
			{
				w.le = le;
				w.str16 = str16;
				w.id32 = le;
				w.fo4 = fo4;
			}
		};
		Widths WidthsOf(const SaveFile& a_save) { return { a_save.isLE(), a_save.str16(), a_save.isFO4() }; }

		GlobalData ReadGlobal(Reader& r, const Widths& a_w)
		{
			GlobalData g;
			g.type = r.u32();
			const auto size = r.u32();
			r.need(size);
			if (g.type == 1001) {
				Reader sub(r.here(), size);
				a_w.apply(sub);
				g.papyrus = std::make_unique<Papyrus>();
				try {
					g.papyrus->read(sub);
				} catch (const FormatError& e) {
					throw FormatError("Papyrus section: " + e.message + Fmt2(" (byte %zu of the Papyrus section)", e.pos), r.pos() + e.pos);
				}
				r.seek(r.pos() + size);
			} else {
				g.raw = r.bytes(size);
			}
			return g;
		}

		void WriteGlobal(Writer& w, const GlobalData& g, const Widths& a_w)
		{
			w.u32(g.type);
			if (g.papyrus) {
				Writer pw;
				a_w.apply(pw);
				g.papyrus->write(pw);
				w.u32(static_cast<std::uint32_t>(pw.size()));
				w.bytes(pw.buf);
			} else {
				w.u32(static_cast<std::uint32_t>(g.raw.size()));
				w.bytes(g.raw);
			}
		}

		ChangeForm ReadChangeForm(Reader& r)
		{
			ChangeForm c;
			c.refID = RefID::read(r);
			c.changeFlags = r.u32();
			c.typeField = r.u8();
			c.version = r.u8();
			switch (c.typeField >> 6) {
			case 0:
				c.length1 = r.u8();
				c.length2 = r.u8();
				break;
			case 1:
				c.length1 = r.u16();
				c.length2 = r.u16();
				break;
			case 2:
				c.length1 = r.u32();
				c.length2 = r.u32();
				break;
			default:
				// 140: width code 3 = no length fields and no data (SkyrimSE.exe 1.6.1170). The game's length reader (0x140601900)
				// reads nothing for it and the lengths stay 0; writing such a kept record back (0x140627c90) copies its type byte
				// and writes no lengths. The game never makes one itself (0x140601810 gives 0, 1 or 2): seen once, type byte 0xFF,
				// Ruby96's save (REFR 00101594), the next record right behind the 9-byte header. Such a type matches no form, so
				// the game skips it. Skyrim LE and Fallout 4: not checked, refused as before.
				if (r.le || r.fo4) {
					throw FormatError("invalid change form length width", r.pos());
				}
				break;
			}
			c.data = r.bytes(c.length1);
			return c;
		}

		void WriteChangeForm(Writer& w, const ChangeForm& c)
		{
			c.refID.write(w);
			w.u32(c.changeFlags);
			w.u8(c.typeField);
			w.u8(c.version);
			switch (c.typeField >> 6) {
			case 0:
				w.u8(static_cast<std::uint8_t>(c.data.size()));
				w.u8(static_cast<std::uint8_t>(c.length2));
				break;
			case 1:
				w.u16(static_cast<std::uint16_t>(c.data.size()));
				w.u16(static_cast<std::uint16_t>(c.length2));
				break;
			case 3:  // no length fields, no data (see ReadChangeForm)
				if (!c.data.empty() || c.length2 != 0) {
					throw std::runtime_error("change form with no length fields has data");
				}
				return;
			default:
				w.u32(static_cast<std::uint32_t>(c.data.size()));
				w.u32(c.length2);
				break;
			}
			w.bytes(c.data);
		}

		std::filesystem::path CosavePath(const std::filesystem::path& a_save, const char* a_ext)
		{
			auto p = a_save;
			p.replace_extension(a_ext);
			return p;
		}
	}

	std::unique_ptr<SaveFile> SaveFile::load(const std::filesystem::path& a_path)
	{
		// a read that fails says which part of the file it was in (for support requests)
		const char* stage = "the file";
		try {
			return loadInner(a_path, stage);
		} catch (const FormatError& e) {
			throw FormatError(e.message + " (while reading " + stage + ")", e.pos);
		} catch (const std::exception& e) {
			throw std::runtime_error(std::string(e.what()) + " (while reading " + stage + ")");
		}
	}

	std::unique_ptr<SaveFile> SaveFile::loadInner(const std::filesystem::path& a_path, const char*& a_stage)
	{
		auto save = std::make_unique<SaveFile>();
		save->path = a_path;

		const auto file = ReadFile(a_path);
		if (file.size() >= 12 && (std::memcmp(file.data(), "BCPS", 4) == 0 || std::memcmp(file.data(), "SFS_SAVEGAME", 12) == 0)) {
			return loadSF(a_path, file, a_stage);  // Starfield (SaveSF.cpp)
		}
		if (file.size() >= 11 && std::memcmp(file.data(), "FO3SAVEGAME", 11) == 0) {
			return loadFNV(a_path, file, a_stage);  // Fallout New Vegas (SaveFNV.cpp)
		}
		Reader     hr(file.data(), file.size());
		a_stage = "the header";
		save->header.read(hr);
		const std::size_t headerEnd = hr.pos();

		a_stage = "the body (unpacking it)";
		std::vector<std::uint8_t> bodyStore;
		const std::uint8_t*       body = nullptr;
		std::size_t               bodyLen = 0;
		if (save->header.compression == Compression::kNone) {
			body = file.data() + headerEnd;
			bodyLen = file.size() - headerEnd;
		} else {
			const auto uncompressed = hr.u32();
			const auto compressed = hr.u32();
			hr.need(compressed);
			if (hr.remaining() > compressed) {
				save->problems.push_back(std::to_string(hr.remaining() - compressed) + " byte(s) after the compressed data");
			}
			if (save->header.compression == Compression::kLZ4) {
				bodyStore = DecompressLZ4(hr.here(), compressed, uncompressed);
			} else if (save->header.compression == Compression::kZlib) {
				bodyStore = DecompressZlib(hr.here(), compressed, uncompressed);
			} else {
				throw std::runtime_error("unknown compression type " + std::to_string(static_cast<int>(save->header.compression)));
			}
			body = bodyStore.data();
			bodyLen = bodyStore.size();
			if (bodyLen != uncompressed) {
				save->problems.push_back("the data unpacks to " + std::to_string(bodyLen) + " bytes, the header says " + std::to_string(uncompressed));
			}
		}
		save->originalBodySize = bodyLen;

		// File-location-table offsets count from the start of the file, as if the body were
		// stored uncompressed right after the header.
		const std::size_t base = save->header.totalSize();
		Reader            r(body, bodyLen);
		auto              at = [&](std::uint32_t a_fileOffset) {
            if (a_fileOffset < base) {
                throw FormatError("file location table offset points into the header", r.pos());
            }
            r.seek(a_fileOffset - base);
		};

		a_stage = "the plugin list";
		save->formVersion = r.u8();
		if (save->isFO4()) {
			save->gameVersion = r.wstring();  // Fallout 4: the game version, before the plugin list
		}
		{
			const auto infoSize = r.u32();
			const auto start = r.pos();
			const auto full = r.u8();
			for (unsigned i = 0; i < full; ++i) {
				save->plugins.full.push_back(r.wstring());
			}
			// light plugins: SE form version 78+; Skyrim LE with LE Light Support writes form version 75 and
			// the same list (a u16 count and the names) when a light plugin is active
			// (Fallout 4: form version 68+)
			if (save->isFO4() ? save->formVersion >= 68 : (save->formVersion >= 78 || (save->isLE() && save->formVersion == 75))) {
				save->plugins.hasLite = true;
				const auto lite = r.u16();
				for (unsigned i = 0; i < lite; ++i) {
					save->plugins.lite.push_back(r.wstring());
				}
			}
			if (r.pos() - start != infoSize) {
				throw FormatError("plugin list size mismatch", r.pos());
			}
		}

		a_stage = "the file location table";
		auto& t = save->flt;
		t.formIDArrayCountOffset = r.u32();
		t.unknownTable3Offset = r.u32();
		t.table1Offset = r.u32();
		t.table2Offset = r.u32();
		t.changeFormsOffset = r.u32();
		t.table3Offset = r.u32();
		t.table1Count = r.u32();
		t.table2Count = r.u32();
		t.table3Count = r.u32() + (save->isFO4() ? 0 : 1);  // Skyrim under-reports table 3 by one (Fallout 4 does not)
		t.changeFormCount = r.u32();
		for (auto& u : t.unused) {
			u = r.u32();
		}

		a_stage = "the form ID array";
		at(t.formIDArrayCountOffset);
		const auto formIDCount = r.u32();
		save->formIDs.reserve(formIDCount);
		for (std::uint32_t i = 0; i < formIDCount; ++i) {
			save->formIDs.push_back(r.u32());
		}

		// each section must end exactly where the file location table says the next one starts:
		// otherwise bytes in between would be lost (or invented) when the save is written again
		auto expect = [&](std::uint32_t a_fileOffset, const char* a_what) {
			if (a_fileOffset >= base && r.pos() != a_fileOffset - base) {
				save->problems.push_back(std::string(a_what) + " does not start where the previous section ends (" +
										 std::to_string(static_cast<long long>(a_fileOffset - base) - static_cast<long long>(r.pos())) +
										 " byte(s) unaccounted for)");
			}
		};
		const auto widths = WidthsOf(*save);
		a_stage = "global data table 1";
		at(t.table1Offset);
		for (std::uint32_t i = 0; i < t.table1Count; ++i) {
			save->table1.push_back(ReadGlobal(r, widths));
		}
		expect(t.table2Offset, "global data table 2");
		a_stage = "global data table 2";
		for (std::uint32_t i = 0; i < t.table2Count; ++i) {
			save->table2.push_back(ReadGlobal(r, widths));
		}
		expect(t.changeFormsOffset, "the change forms");
		a_stage = "the change forms";
		save->changeForms.reserve(t.changeFormCount);
		for (std::uint32_t i = 0; i < t.changeFormCount; ++i) {
			save->changeForms.push_back(ReadChangeForm(r));
		}
		expect(t.table3Offset, "global data table 3");
		a_stage = "global data table 3 (Papyrus)";
		for (std::uint32_t i = 0; i < t.table3Count; ++i) {
			save->table3.push_back(ReadGlobal(r, widths));
		}
		expect(t.formIDArrayCountOffset, "the form ID array");
		a_stage = "the visited worldspaces";

		r.seek(t.formIDArrayCountOffset - base + 4 + 4 * static_cast<std::size_t>(formIDCount));
		const auto wsCount = r.u32();
		for (std::uint32_t i = 0; i < wsCount; ++i) {
			save->visitedWorldspaces.push_back(r.u32());
		}
		save->unknown3 = r.bytes(r.remaining());

		std::error_code ec;
		const auto      co = CosavePath(a_path, save->cosaveExt());
		if (std::filesystem::exists(co, ec)) {
			save->cosave = ReadFile(co);
		}

		a_stage = "the checks after reading";
		save->reindexChangeForms();
		if (auto* p = save->papyrus()) {
			p->reindex();
			for (auto& msg : p->check()) {
				save->problems.push_back("Papyrus: " + msg);
			}
		}
		return save;
	}

	// ---- a save that cannot be opened: what is wrong with it ---------------------------------------------------

	std::vector<std::string> DiagnoseDamagedSave(const std::filesystem::path& a_path)
	{
		std::vector<std::string> out;
		auto add = [&](std::string a_line) { out.push_back(std::move(a_line)); };
		auto mb = [](std::size_t a_bytes) {
			char b[32];
			std::snprintf(b, sizeof(b), "%.1f MB", a_bytes / 1048576.0);
			return std::string(b);
		};
		constexpr std::size_t kLimit = 0x08000000;  // the game writes at most 128 MB of save data (134,217,728 bytes)

		std::vector<std::uint8_t> file;
		try {
			file = ReadFile(a_path);
		} catch (const std::exception& e) {
			add(std::string("The file cannot be read: ") + e.what());
			return out;
		}
		add("File size: " + std::to_string(file.size()) + " bytes (" + mb(file.size()) + ").");
		if (file.empty() || std::all_of(file.begin(), file.end(), [](std::uint8_t c) { return c == 0; })) {
			add("VERDICT: the file holds nothing but zeros: the game or Windows never wrote the save to disk (crash or power loss "
				"while saving). It cannot be repaired. Load an earlier save.");
			return out;
		}
		if (file.size() >= 12 && (std::memcmp(file.data(), "BCPS", 4) == 0 || std::memcmp(file.data(), "SFS_SAVEGAME", 12) == 0)) {
			add("Starfield save: no further analysis for it.");
			return out;
		}

		SaveFile s;
		Reader   hr(file.data(), file.size());
		try {
			s.header.read(hr);
		} catch (const std::exception& e) {
			add(std::string("VERDICT: the start of the file (the header) is damaged or this is not a Skyrim or Fallout 4 save: ") + e.what() +
				". It cannot be repaired. Load an earlier save.");
			return out;
		}
		const auto& h = s.header;
		add("Character: " + h.playerName + ", level " + std::to_string(h.playerLevel) + ", " + h.location + ", save number " +
			std::to_string(h.saveNumber) + ".");

		// the body, unpacked as far as the file has it
		std::vector<std::uint8_t> bodyStore;
		const std::uint8_t*       body = nullptr;
		std::size_t               bodyLen = 0;
		bool                      cutOnDisk = false;
		std::size_t               expected = 0;
		if (h.compression == Compression::kNone) {
			body = file.data() + hr.pos();
			bodyLen = file.size() - hr.pos();
		} else {
			if (hr.remaining() < 8) {
				add("VERDICT: the file ends right after the header: the rest of the save was never written to disk. It cannot be "
					"repaired. Load an earlier save.");
				return out;
			}
			const auto uncompressed = hr.u32();
			const auto compressed = hr.u32();
			expected = uncompressed;
			const std::size_t have = std::min<std::size_t>(compressed, hr.remaining());
			if (have < compressed) {
				cutOnDisk = true;
				add("The file is cut off: only " + std::to_string(have) + " of the " + std::to_string(compressed) +
					" bytes of packed save data are in it. The game, Windows or a cloud sync stopped while the file was written.");
			}
			bodyStore.resize(uncompressed);
			if (h.compression == Compression::kLZ4) {
				const int n = LZ4_decompress_safe_partial(reinterpret_cast<const char*>(hr.here()), reinterpret_cast<char*>(bodyStore.data()),
					static_cast<int>(have), static_cast<int>(uncompressed), static_cast<int>(uncompressed));
				bodyStore.resize(n > 0 ? static_cast<std::size_t>(n) : 0);
			} else {
				try {
					bodyStore = DecompressZlib(hr.here(), have, uncompressed);
				} catch (const std::exception&) {
					bodyStore.clear();
				}
			}
			if (bodyStore.size() < uncompressed) {
				add("Only " + std::to_string(bodyStore.size()) + " of " + std::to_string(uncompressed) +
					" bytes of save data could be unpacked" + (cutOnDisk ? " (the file is cut off)." : ": the packed data is damaged."));
			}
			body = bodyStore.data();
			bodyLen = bodyStore.size();
		}
		const std::size_t base = h.totalSize();
		const bool        atLimit = expected ? base + expected >= kLimit : base + bodyLen >= kLimit;
		if (atLimit) {
			add("The save data is " + std::to_string(base + (expected ? expected : bodyLen)) +
				" bytes: exactly the game's limit of 128 MB (134,217,728 bytes). The game cannot write a bigger save: it stopped "
				"writing there without a warning, and everything after that point is missing from the file.");
		}

		Reader r(body, bodyLen);
		std::vector<std::string> missing;
		std::string              stopped;  // the part where reading stopped
		std::unique_ptr<Papyrus> pap;
		std::size_t              papSize = 0, papHave = 0, cfBytes = 0;
		std::uint32_t            cfRead = 0;
		try {
			s.formVersion = r.u8();
			if (s.isFO4()) {
				s.gameVersion = r.wstring();
			}
			const auto infoSize = r.u32();
			r.seek(r.pos() + infoSize);
			auto& t = s.flt;
			t.formIDArrayCountOffset = r.u32();
			t.unknownTable3Offset = r.u32();
			t.table1Offset = r.u32();
			t.table2Offset = r.u32();
			t.changeFormsOffset = r.u32();
			t.table3Offset = r.u32();
			t.table1Count = r.u32();
			t.table2Count = r.u32();
			t.table3Count = r.u32() + (s.isFO4() ? 0 : 1);
			t.changeFormCount = r.u32();

			const std::size_t end = base + bodyLen;
			auto gone = [&](std::uint32_t a_off, const char* a_what) {
				if (a_off >= end) {
					missing.push_back(a_what);
				}
			};
			gone(t.table1Offset, "global data table 1");
			gone(t.table2Offset, "global data table 2");
			gone(t.changeFormsOffset, "the change forms");
			gone(t.table3Offset, "global data table 3");
			gone(t.formIDArrayCountOffset, "the form ID list (what every reference in the save points to)");
			gone(t.unknownTable3Offset, "the visited worldspaces and the last table");

			const auto widths = WidthsOf(s);
			auto readGlobals = [&](std::uint32_t a_count, const char* a_what) {
				for (std::uint32_t i = 0; i < a_count; ++i) {
					stopped = a_what;
					const auto type = r.u32();
					const auto size = r.u32();
					if (type == 1001) {
						papSize = size;
						papHave = std::min<std::size_t>(size, r.remaining());
						Reader sub(r.here(), papHave);
						widths.apply(sub);
						pap = std::make_unique<Papyrus>();
						stopped = "the scripts (Papyrus)";
						pap->read(sub);  // throws where it stops; what was read stays in *pap
					}
					r.need(size);
					r.seek(r.pos() + size);
				}
			};
			if (t.table1Offset < base) {
				throw FormatError("file location table damaged", r.pos());
			}
			r.seek(t.table1Offset - base);
			readGlobals(t.table1Count, "global data table 1");
			readGlobals(t.table2Count, "global data table 2");
			stopped = "the change forms";
			const auto cfStart = r.pos();
			for (; cfRead < t.changeFormCount; ++cfRead) {
				ReadChangeForm(r);
			}
			cfBytes = r.pos() - cfStart;
			readGlobals(t.table3Count, "global data table 3");
			stopped.clear();
		} catch (const std::exception& e) {
			if (stopped.empty()) {
				stopped = "the plugin list / file location table";
			}
			add("Reading stops in " + stopped + ": " + e.what());
		}
		if (cfBytes) {
			add("Change forms: " + std::to_string(cfRead) + " (" + mb(cfBytes) + ").");
		}
		if (!missing.empty()) {
			std::string m;
			for (const auto& x : missing) {
				m += (m.empty() ? "" : ", ") + x;
			}
			add("Missing from the file (never written): " + m + ".");
		}

		// the scripts: what fills them
		bool flood = false;
		if (pap) {
			auto& p = *pap;
			std::size_t withData = 0;
			std::map<std::string, std::size_t> bottom, top;
			for (const auto& as : p.activeScripts) {
				if (!as.data || as.data->frames.empty()) {
					continue;
				}
				++withData;
				const auto& b = as.data->frames.front();
				const auto& t = as.data->frames.back();
				++bottom[p.str(b.scriptName) + "." + p.str(b.event)];
				++top[p.str(t.scriptName) + "." + p.str(t.event)];
			}
			add("Scripts (Papyrus): " + mb(papSize) + (papHave < papSize ? " (only " + mb(papHave) + " of it in the file)" : std::string()) +
				"; " + std::to_string(p.instances.size()) + " script instances, " + std::to_string(p.activeScripts.size()) +
				" running threads (a normal save has a few hundred), " + std::to_string(p.suspended1.size() + p.suspended2.size()) +
				" queued calls.");
			flood = p.activeScripts.size() > 5000 || p.suspended1.size() + p.suspended2.size() > 5000;
			auto list = [&](const std::map<std::string, std::size_t>& a_m, const char* a_title) {
				std::vector<std::pair<std::size_t, std::string>> v;
				for (const auto& [k, n] : a_m) {
					v.emplace_back(n, k);
				}
				std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
				add(a_title);
				for (std::size_t i = 0; i < v.size() && i < 10; ++i) {
					add("    " + std::to_string(v[i].first) + "  " + v[i].second);
				}
			};
			if (withData) {
				add("Of the " + std::to_string(withData) + " threads that could be read:");
				list(bottom, "  started by (script.event):");
				list(top, "  running now (script.function):");
			}
		}

		// the verdict, in plain words
		const bool tailGone = !missing.empty() || cutOnDisk || (expected && bodyLen < expected);
		if (atLimit) {
			add(std::string("VERDICT: the save hit the game's 128 MB limit and the game never wrote its end. It cannot be repaired: the "
							"missing parts cannot be rebuilt. Saves made after it in the same game will most likely have the same problem.") +
				(flood ? " The cause is the flood of running scripts above: they piled up until the save was too big. Load an earlier "
						 "save, open it in ReSaver Plus, clear the flood (Save check), and fix or remove the mod whose script floods."
					   : " Load an earlier save and look for what makes the saves grow (Save check in ReSaver Plus)."));
		} else if (tailGone) {
			add("VERDICT: the end of the save is missing from the file. It cannot be repaired. Load an earlier save.");
		} else if (flood) {
			add("VERDICT: the scripts in this save are flooded (see above), and part of them could not be read. Load an earlier save, "
				"open it in ReSaver Plus and clear the flood (Save check), then fix or remove the mod whose script floods.");
		} else {
			add("VERDICT: the file is complete, but the part named above is damaged or in a form ReSaver Plus does not know. Please "
				"report it with this text and the save.");
		}
		return out;
	}

	std::vector<std::uint8_t> SaveFile::buildBody() const
	{
		if (isSF()) {
			return BuildBodySF(*this);  // Starfield: the whole SFS_SAVEGAME data (header included), offsets recomputed
		}
		if (isFNV()) {
			return BuildFNV(*this);  // Fallout New Vegas: the whole file (never compressed), offsets recomputed
		}
		const std::size_t base = header.totalSize();

		const auto widths = WidthsOf(*this);
		Writer     w;
		w.u8(formVersion);
		if (isFO4()) {
			w.wstring(gameVersion);
		}
		{
			Writer pw;
			pw.u8(static_cast<std::uint8_t>(plugins.full.size()));
			for (const auto& p : plugins.full) {
				pw.wstring(p);
			}
			if (plugins.hasLite) {
				pw.u16(static_cast<std::uint16_t>(plugins.lite.size()));
				for (const auto& p : plugins.lite) {
					pw.wstring(p);
				}
			}
			w.u32(static_cast<std::uint32_t>(pw.size()));
			w.bytes(pw.buf);
		}

		const std::size_t fltAt = w.size();
		for (int i = 0; i < 25; ++i) {
			w.u32(0);  // patched below
		}

		const auto t1 = static_cast<std::uint32_t>(base + w.size());
		for (const auto& g : table1) {
			WriteGlobal(w, g, widths);
		}
		const auto t2 = static_cast<std::uint32_t>(base + w.size());
		for (const auto& g : table2) {
			WriteGlobal(w, g, widths);
		}
		const auto cf = static_cast<std::uint32_t>(base + w.size());
		for (const auto& c : changeForms) {
			WriteChangeForm(w, c);
		}
		const auto t3 = static_cast<std::uint32_t>(base + w.size());
		for (const auto& g : table3) {
			WriteGlobal(w, g, widths);
		}
		const auto fid = static_cast<std::uint32_t>(base + w.size());
		w.u32(static_cast<std::uint32_t>(formIDs.size()));
		for (auto id : formIDs) {
			w.u32(id);
		}
		w.u32(static_cast<std::uint32_t>(visitedWorldspaces.size()));
		for (auto id : visitedWorldspaces) {
			w.u32(id);
		}
		const auto u3 = static_cast<std::uint32_t>(base + w.size());
		w.bytes(unknown3);

		std::uint32_t vals[10] = { fid, u3, t1, t2, cf, t3,
			static_cast<std::uint32_t>(table1.size()), static_cast<std::uint32_t>(table2.size()),
			static_cast<std::uint32_t>(table3.size() - (isFO4() ? 0 : 1)), static_cast<std::uint32_t>(changeForms.size()) };
		for (int i = 0; i < 10; ++i) {
			w.patch32(fltAt + 4 * i, vals[i]);
		}
		for (int i = 0; i < 15; ++i) {
			w.patch32(fltAt + 40 + 4 * i, flt.unused[i]);
		}
		return std::move(w.buf);
	}

	std::vector<std::uint8_t> SaveFile::serialize() const
	{
		if (isSF()) {
			return serializeSF();
		}
		if (isFNV()) {
			return buildBody();
		}
		const auto body = buildBody();
		Writer     out;
		header.write(out);
		switch (header.compression) {
		case Compression::kNone:
			out.bytes(body);
			break;
		case Compression::kLZ4:
			{
				const auto c = CompressLZ4(body);
				out.u32(static_cast<std::uint32_t>(body.size()));
				out.u32(static_cast<std::uint32_t>(c.size()));
				out.bytes(c);
				break;
			}
		case Compression::kZlib:
			{
				const auto c = CompressZlib(body);
				out.u32(static_cast<std::uint32_t>(body.size()));
				out.u32(static_cast<std::uint32_t>(c.size()));
				out.bytes(c);
				break;
			}
		}
		return std::move(out.buf);
	}

	void SaveFile::save(const std::filesystem::path& a_path) const { write(a_path, false); }

	SaveFile::WriteResult SaveFile::write(const std::filesystem::path& a_path, bool a_backup) const
	{
		WriteResult     res;
		std::error_code ec;
		// Starfield: an .sfse next to the save is kept byte for byte (SFSE defines no co-save format: Cosave.h)
		const auto      co = CosavePath(a_path, cosaveExt());
		auto            tmp = a_path;
		tmp += ".tmp";
		auto tmpCo = co;
		tmpCo += ".tmp";
		auto cleanup = [&] {
			std::error_code e;
			std::filesystem::remove(tmp, e);
			std::filesystem::remove(tmpCo, e);
		};

		// 1. stage both files and check the new save reads back
		try {
			WriteFile(tmp, serialize());
			if (!cosave.empty()) {
				WriteFile(tmpCo, cosave);
			}
			auto check = SaveFile::load(tmp);
			if (isSF() && !check->problems.empty()) {
				throw std::runtime_error("the written save does not read back cleanly: " + check->problems.front());
			}
			if (!check->papyrus()) {
				throw std::runtime_error("the written save has no Papyrus section");
			}
		} catch (const std::exception& e) {
			cleanup();
			throw std::runtime_error(std::string("could not write the new save (nothing was changed): ") + e.what());
		}

		// 2. back up what is there, as one generation for both files
		const bool hadEss = std::filesystem::exists(a_path, ec);
		const bool hadCo = std::filesystem::exists(co, ec);
		if (a_backup && (hadEss || hadCo)) {
			std::string suffix = ".bak";
			for (int n = 2;; ++n) {
				auto b1 = a_path;
				b1 += suffix;
				auto b2 = co;
				b2 += suffix;
				if (!std::filesystem::exists(b1, ec) && !std::filesystem::exists(b2, ec)) {
					break;
				}
				suffix = ".bak" + std::to_string(n);
			}
			if (hadEss) {
				res.backup = a_path;
				res.backup += suffix;
				if (!std::filesystem::copy_file(a_path, res.backup, ec) || ec) {
					cleanup();
					throw std::runtime_error("could not back up " + a_path.filename().string() + " (" + ec.message() + "); nothing was changed");
				}
			}
			if (hadCo) {
				res.cosaveBackup = co;
				res.cosaveBackup += suffix;
				if (!std::filesystem::copy_file(co, res.cosaveBackup, ec) || ec) {
					cleanup();
					throw std::runtime_error("could not back up " + co.filename().string() + " (" + ec.message() + "); nothing was changed");
				}
			}
		}

		// 3. put them in place: the save, then the co-save; roll the save back if the co-save fails
		std::filesystem::rename(tmp, a_path, ec);
		if (ec) {
			cleanup();
			throw std::runtime_error("could not replace " + a_path.filename().string() + " (" + ec.message() + "); nothing was changed");
		}
		if (!cosave.empty()) {
			std::filesystem::rename(tmpCo, co, ec);
			if (ec) {
				const auto      why = ec.message();
				std::error_code e2;
				bool            restored = false;
				if (!res.backup.empty()) {
					restored = std::filesystem::copy_file(res.backup, a_path, std::filesystem::copy_options::overwrite_existing, e2) && !e2;
				} else if (!hadEss) {
					restored = std::filesystem::remove(a_path, e2) && !e2;
				}
				cleanup();
				throw std::runtime_error("could not write the co-save " + co.filename().string() + " (" + why + "); " +
										 (restored ? "the save was put back as it was" : "the save could not be put back: restore it from its .bak copy"));
			}
		}
		return res;
	}

	Papyrus* SaveFile::papyrus()
	{
		for (auto& g : table3) {
			if (g.papyrus) {
				return g.papyrus.get();
			}
		}
		return nullptr;
	}

	std::uint32_t SaveFile::formIDOf(const RefID& a_id) const
	{
		switch (a_id.type()) {
		case RefID::Type::kDefault:
			return a_id.value();
		case RefID::Type::kCreated:
			return 0xFF000000u | a_id.value();
		case RefID::Type::kFormIdx:
			{
				const auto idx = a_id.value();
				if (idx == 0 || idx > formIDs.size()) {
					return 0;
				}
				return formIDs[idx - 1];
			}
		default:
			return 0;
		}
	}

	std::string SaveFile::pluginOf(std::uint32_t a_formID) const
	{
		const std::uint32_t top = a_formID >> 24;
		if (top == 0xFF) {
			return "Created";
		}
		if (top == 0xFD && isSF()) {
			// Starfield medium plugins: FD, an 8-bit index, a 16-bit form id (data: the indices in Save1471's form ID array fit
			// its 2 medium plugins)
			const std::uint32_t med = (a_formID >> 16) & 0xFF;
			return med < plugins.medium.size() ? plugins.medium[med] : "?";
		}
		if (top == 0xFE) {
			const std::uint32_t lite = (a_formID >> 12) & 0xFFF;
			return lite < plugins.lite.size() ? plugins.lite[lite] : "?";
		}
		return top < plugins.full.size() ? plugins.full[top] : "?";
	}

	void SaveFile::reindexChangeForms()
	{
		_cfIdx.clear();
		_cfIdx.reserve(changeForms.size());
		for (std::size_t i = 0; i < changeForms.size(); ++i) {
			_cfIdx[changeForms[i].refID.data] = i;
		}
	}

	ChangeForm* SaveFile::findChangeForm(const RefID& a_id)
	{
		auto it = _cfIdx.find(a_id.data);
		return it == _cfIdx.end() ? nullptr : &changeForms[it->second];
	}

	std::vector<std::string> DescribeSave(const SaveFile& a_save, bool a_detail)
	{
		std::vector<std::string> out;
		char                     b[512];
		auto add = [&](const char* f, auto... a) {
			std::snprintf(b, sizeof(b), f, a...);
			out.emplace_back(b);
		};
		const auto& h = a_save.header;
		add("game: %s%s%s", a_save.gameTitle(), a_save.gameVersion.empty() ? "" : " ", a_save.gameVersion.c_str());
		add("format: %s, save version %u, form version %u, %s, header %u bytes, screenshot %ux%u", h.magic.c_str(), h.version,
			static_cast<unsigned>(a_save.formVersion), a_save.isSF() ? "zlib chunks (BCPS)" : h.compression == Compression::kLZ4 ? "LZ4" : h.compression == Compression::kZlib ? "zlib" : "uncompressed",
			h.partialSize(), h.shotWidth, h.shotHeight);
		if (a_save.isFNV()) {
			add("character: %s, level %u, %s, karma: %s, play time %s, save number %u, language %s", h.playerName.c_str(), h.playerLevel, h.location.c_str(),
				h.fnvKarma.c_str(), h.gameDate.c_str(), h.saveNumber, h.fnvLanguage.c_str());
		} else {
			add("character: %s, level %u, %s, %s, save number %u", h.playerName.c_str(), h.playerLevel, h.location.c_str(), h.race.c_str(), h.saveNumber);
		}
		add("body: %zu bytes; co-save (%s): %zu bytes", a_save.originalBodySize, a_save.cosaveExt(), a_save.cosave.size());
		if (a_save.isSF()) {
			const auto& c = a_save.sfContainer;
			add("starfield: engine version %u, save version %u, created with %s; container %s (%zu chunks of 0x%llx, %zu stored raw, level %u)",
				h.version, static_cast<unsigned>(h.sfSaveVersion), a_save.sfCreatedVersion.c_str(), c.present ? "BCPS" : "none (bare data)", c.chunks,
				static_cast<unsigned long long>(c.chunkSize), c.storedChunks, static_cast<unsigned>(c.level));
			add("plugins: %zu full, %zu light, %zu medium%s", a_save.plugins.full.size(), a_save.plugins.lite.size(), a_save.plugins.medium.size(),
				a_save.plugins.sfExtras ? " (with Creations details)" : "");
		} else {
			add("plugins: %zu full, %zu light%s", a_save.plugins.full.size(), a_save.plugins.lite.size(), a_save.plugins.hasLite ? "" : " (no light plugin list)");
		}
		if (a_detail) {
			for (std::size_t i = 0; i < a_save.plugins.full.size(); ++i) {
				add("  %02zX %s", i, a_save.plugins.full[i].c_str());
			}
			for (std::size_t i = 0; i < a_save.plugins.lite.size(); ++i) {
				add("  FE%03zX %s", i, a_save.plugins.lite[i].c_str());
			}
			for (std::size_t i = 0; i < a_save.plugins.medium.size(); ++i) {
				add("  FD%02zX %s", i, a_save.plugins.medium[i].c_str());
			}
		}
		const auto& t = a_save.flt;
		add("file location table: form IDs at %u, table 1 at %u (%u), table 2 at %u (%u), change forms at %u (%u), table 3 at %u (%u)",
			t.formIDArrayCountOffset, t.table1Offset, t.table1Count, t.table2Offset, t.table2Count, t.changeFormsOffset, t.changeFormCount,
			t.table3Offset, t.table3Count);
		auto tables = [&](const char* a_name, const std::vector<GlobalData>& a_t) {
			std::string s;
			for (const auto& g : a_t) {
				s += (s.empty() ? "" : ", ") + std::to_string(g.type) + (g.papyrus ? "(Papyrus)" : ":" + std::to_string(g.raw.size()));
			}
			add("%s: %s", a_name, s.c_str());
		};
		tables("global data 1 (type:bytes)", a_save.table1);
		tables("global data 2", a_save.table2);
		if (!a_save.isFNV()) {
			tables("global data 3", a_save.table3);
		} else {
			add("no Papyrus section: Fallout New Vegas saves have none (the game's scripts are not Papyrus)");
		}
		if (a_save.isSF()) {
			add("form IDs: %zu; strings: %zu; unknown table 3: %zu bytes; created-ID section: %zu bytes", a_save.formIDs.size(), a_save.sfStrings.size(),
				a_save.sfUnknownTable3.size(), a_save.sfCreated.size());
		} else {
			add("form IDs: %zu; visited worldspaces: %zu; data after them: %zu bytes", a_save.formIDs.size(), a_save.visitedWorldspaces.size(), a_save.unknown3.size());
		}
		{
			std::map<std::string, std::size_t> byType;
			for (const auto& c : a_save.changeForms) {
				++byType[a_save.cfTypeName(c)];
			}
			std::string s;
			for (const auto& [k, v] : byType) {
				s += (s.empty() ? "" : ", ") + k + " " + std::to_string(v);
			}
			add("change forms: %zu (%s)", a_save.changeForms.size(), s.c_str());
		}
		if (a_save.sfPapyrusRaw()) {
			for (const auto& g : a_save.table3) {
				if (g.sfRawPapyrus) {
					add("Papyrus: %zu bytes, not read (kept as it is)", g.raw.size());
				}
			}
		} else if (const auto* p = a_save.papyrus(); p && p->invalid) {
			add("Papyrus: FLAGGED INVALID by the game (header 0xFFFF, %zu byte(s) after it): its script engine was not paused when it "
				"saved, so it wrote no script data; loading this save, the game ignores Papyrus entirely",
				p->tail.size());
		} else if (p) {
			add("Papyrus: header %u, strings %zu (%s-bit indices), ids %s-bit, scripts %zu, structs %zu, script instances %zu, references %zu, struct "
				"instances %zu, arrays %zu, threads %zu, function messages %zu, suspended %zu + %zu, unknown ids %zu, queued unbinds %zu, other data %zu bytes",
				static_cast<unsigned>(p->header), p->strings.size(), a_save.str16() ? "16" : "32", a_save.isLE() ? "32" : "64", p->scripts.size(),
				p->structs.size(), p->instances.size(), p->references.size(), p->structInstances.size(), p->arrays.size(), p->activeScripts.size(),
				p->functionMessages.size(), p->suspended1.size(), p->suspended2.size(), p->unknownIDs.size(), p->unbinds.size(), p->tail.size());
			if (a_detail) {
				for (const auto& a : p->activeScripts) {
					if (!a.data) {
						add("  thread %08X: no data", a.id);
						continue;
					}
					const auto& d = *a.data;
					std::string top;
					if (!d.frames.empty()) {
						top = p->str(d.frames.back().scriptName) + "." + p->str(d.frames.back().event);
					}
					add("  thread %08X: version %d.%d, flag %u, %s%s, %zu frame(s)%s, top %s", a.id, d.major, d.minor, static_cast<unsigned>(d.flag),
						d.fragment ? (d.fragment->kind == 2 ? "fragment kind 2" : ("fragment " + d.fragment->typeCode).c_str()) : "no fragment",
						d.attached ? ", attached to an object" : "", d.frames.size(), d.unknown5 ? "" : ", no byte after the frames", top.c_str());
				}
			}
		} else {
			add("Papyrus: none");
		}
		for (const auto& pr : a_save.problems) {
			add("problem: %s", pr.c_str());
		}
		return out;
	}

	bool ReadSaveHeader(const std::filesystem::path& a_save, Header& a_header)
	{
		std::ifstream f(a_save, std::ios::binary);
		std::uint8_t  head[17];
		if (!f.read(reinterpret_cast<char*>(head), 17)) {
			return false;
		}
		if (std::memcmp(head, "BCPS", 4) == 0) {
			// Starfield: the header is in the first chunk of the container
			try {
				std::vector<std::uint8_t> c(0x48);
				std::memcpy(c.data(), head, 17);
				if (!f.read(reinterpret_cast<char*>(c.data() + 17), 0x48 - 17)) {
					return false;
				}
				std::uint64_t table = 0, data = 0, total = 0, chunk = 0;
				std::memcpy(&table, c.data() + 8, 8);
				std::memcpy(&data, c.data() + 0x18, 8);
				std::memcpy(&total, c.data() + 0x20, 8);
				std::memcpy(&chunk, c.data() + 0x30, 8);
				std::uint32_t first = 0;
				if (table != 0x48 || !chunk || chunk > (1u << 26) || data > (1u << 20) || !f.read(reinterpret_cast<char*>(&first), 4) || !first ||
					first > chunk) {
					return false;
				}
				// unpack only the first chunk: a container of that one chunk
				const std::size_t ulen = static_cast<std::size_t>(std::min<std::uint64_t>(chunk, total));
				std::vector<std::uint8_t> in(first);
				f.seekg(static_cast<std::streamoff>(data));
				if (!f.read(reinterpret_cast<char*>(in.data()), first)) {
					return false;
				}
				std::vector<std::uint8_t> out;
				if (first == ulen) {
					out = std::move(in);
				} else {
					out.resize(ulen);
					mz_ulong len = static_cast<mz_ulong>(ulen);
					if (mz_uncompress(out.data(), &len, in.data(), first) != MZ_OK || len != ulen) {
						return false;
					}
				}
				Reader r(out.data(), out.size());
				a_header.read(r);
				return a_header.isSF();
			} catch (...) {
				return false;
			}
		}
		if (std::memcmp(head, "FO3SAVEGAME", 11) == 0) {
			// Fallout New Vegas: header size, the header, then the RGB screenshot
			try {
				std::uint32_t hs = 0;
				std::memcpy(&hs, head + 11, 4);
				if (hs < 30 || hs > 65536) {
					return false;
				}
				std::vector<std::uint8_t> buf(15 + hs);
				std::memcpy(buf.data(), head, 17);
				if (!f.read(reinterpret_cast<char*>(buf.data() + 17), static_cast<std::streamsize>(buf.size() - 17))) {
					return false;
				}
				std::uint32_t w = 0, h = 0;
				std::memcpy(&w, buf.data() + 15 + 4 + 1 + 64 + 1, 4);
				std::memcpy(&h, buf.data() + 15 + 4 + 1 + 64 + 1 + 5, 4);
				if (w > 4096 || h > 4096) {
					return false;
				}
				const auto shot = static_cast<std::size_t>(w) * h * 3;
				buf.resize(15 + hs + shot);
				if (shot && !f.read(reinterpret_cast<char*>(buf.data() + 15 + hs), static_cast<std::streamsize>(shot))) {
					return false;
				}
				Reader r(buf.data(), buf.size());
				ReadHeaderFNV(r, a_header);
				return true;
			} catch (...) {
				return false;
			}
		}
		// "TESV_SAVEGAME" (13) or "FO4_SAVEGAME" (12), then the header size
		std::size_t magicLen = 0;
		bool        fo4 = false;
		if (std::memcmp(head, "TESV_SAVEGAME", 13) == 0) {
			magicLen = 13;
		} else if (std::memcmp(head, "FO4_SAVEGAME", 12) == 0) {
			magicLen = 12;
			fo4 = true;
		} else {
			return false;
		}
		std::uint32_t hs = 0;
		std::memcpy(&hs, head + magicLen, 4);
		if (hs < 30 || hs > 65536) {
			return false;
		}
		const std::size_t pre = magicLen + 4;
		// header, then at most a 4096x4096 RGBA screenshot (real ones are 320x192 or so)
		std::vector<std::uint8_t> buf(pre + hs);
		std::memcpy(buf.data(), head, 17);
		if (pre + hs > 17 && !f.read(reinterpret_cast<char*>(buf.data() + 17), static_cast<std::streamsize>(pre + hs - 17))) {
			return false;
		}
		std::uint32_t version = 0, w = 0, h = 0;
		std::memcpy(&version, buf.data() + pre, 4);
		const bool        le = !fo4 && version < 12;
		const std::size_t end = pre + hs - (fo4 || le ? 0 : 2);
		std::memcpy(&w, buf.data() + end - 8, 4);
		std::memcpy(&h, buf.data() + end - 4, 4);
		if (w > 4096 || h > 4096) {
			return false;
		}
		const std::size_t shot = std::size_t(w) * h * (le ? 3 : 4);
		buf.resize(pre + hs + shot);
		if (shot && !f.read(reinterpret_cast<char*>(buf.data() + pre + hs), static_cast<std::streamsize>(shot))) {
			return false;
		}
		try {
			Reader r(buf.data(), buf.size());
			a_header.read(r);
			return true;
		} catch (...) {
			return false;
		}
	}

	// (132) the plugin list alone, for the save gallery's smart filter and Missing mods column. Skyrim SE/AE packs the body
	// (LZ4, or zlib): only its start is unpacked, as far as the plugin list goes (it is the first thing in the body, as
	// loadInner reads it). Starfield and New Vegas: SaveSF.cpp / SaveFNV.cpp.
	bool ReadSavePlugins(const std::filesystem::path& a_save, PluginInfo& a_out)
	{
		a_out = PluginInfo{};
		std::uint8_t head[12]{};
		{
			std::ifstream f(a_save, std::ios::binary);
			if (!f.read(reinterpret_cast<char*>(head), 12)) {
				return false;
			}
		}
		try {
			if (std::memcmp(head, "BCPS", 4) == 0 || std::memcmp(head, "SFS_SAVEGAME", 12) == 0) {
				return ReadSavePluginsSF(ReadFile(a_save), a_out);
			}
			if (std::memcmp(head, "FO3SAVEGAME", 11) == 0) {
				return ReadSavePluginsFNV(ReadFile(a_save), a_out);
			}
			Header h;
			if (!ReadSaveHeader(a_save, h)) {
				return false;
			}
			std::ifstream f(a_save, std::ios::binary);
			f.seekg(static_cast<std::streamoff>(h.totalSize()));
			std::vector<std::uint8_t> body;
			if (h.compression == Compression::kNone) {
				body.resize(1u << 20);  // the list is at most 254 + 4096 names
				f.read(reinterpret_cast<char*>(body.data()), static_cast<std::streamsize>(body.size()));
				body.resize(static_cast<std::size_t>(f.gcount()));
			} else {
				std::uint32_t sizes[2]{};
				if (!f.read(reinterpret_cast<char*>(sizes), 8)) {
					return false;
				}
				const std::size_t uncompressed = sizes[0], compressed = sizes[1];
				const std::size_t want = std::min<std::size_t>(uncompressed, 1u << 20);
				auto unpack = [&](std::size_t a_in) -> bool {
					std::vector<std::uint8_t> in(a_in);
					f.clear();
					f.seekg(static_cast<std::streamoff>(h.totalSize() + 8));
					if (!f.read(reinterpret_cast<char*>(in.data()), static_cast<std::streamsize>(a_in))) {
						return false;
					}
					body.assign(want, 0);
					if (h.compression == Compression::kLZ4) {
						// a_in may be only the start of the block: the target is then at most the block's size (lz4.h, note 5)
						const int n = LZ4_decompress_safe_partial(reinterpret_cast<const char*>(in.data()), reinterpret_cast<char*>(body.data()),
							static_cast<int>(a_in), static_cast<int>(want), static_cast<int>(want));
						if (n < 0) {
							return false;
						}
						body.resize(static_cast<std::size_t>(n));
						return true;
					}
					mz_stream z{};
					if (mz_inflateInit(&z) != MZ_OK) {
						return false;
					}
					z.next_in = in.data();
					z.avail_in = static_cast<unsigned int>(a_in);
					z.next_out = body.data();
					z.avail_out = static_cast<unsigned int>(want);
					const int st = mz_inflate(&z, MZ_SYNC_FLUSH);
					const auto out = want - z.avail_out;
					mz_inflateEnd(&z);
					if (st != MZ_OK && st != MZ_STREAM_END && st != MZ_BUF_ERROR) {
						return false;
					}
					body.resize(out);
					return true;
				};
				if (!unpack(std::min<std::size_t>(compressed, 2u << 20)) && (compressed <= (2u << 20) || !unpack(compressed))) {
					return false;
				}
			}
			Reader r(body.data(), body.size());
			const auto formVersion = r.u8();
			if (h.isFO4()) {
				r.wstring();  // the game version
			}
			const auto infoSize = r.u32();
			const auto start = r.pos();
			r.need(infoSize);
			const auto full = r.u8();
			for (unsigned i = 0; i < full; ++i) {
				a_out.full.push_back(r.wstring());
			}
			if (h.isFO4() ? formVersion >= 68 : (formVersion >= 78 || (h.isLE() && formVersion == 75))) {
				a_out.hasLite = true;
				const auto lite = r.u16();
				for (unsigned i = 0; i < lite; ++i) {
					a_out.lite.push_back(r.wstring());
				}
			}
			return r.pos() - start == infoSize;
		} catch (...) {
			a_out = PluginInfo{};
			return false;
		}
	}

	std::filesystem::path EditedSaveName(const std::filesystem::path& a_save, const std::string& a_tag, bool a_unique)
	{
		std::string tag;
		for (char c : a_tag) {
			if (std::isalnum(static_cast<unsigned char>(c))) {
				tag += c;
			}
		}
		const auto stem = a_save.stem().u8string();
		const std::string s(stem.begin(), stem.end());
		// ..._<14 digits><old tag?>_<digits>_<digits> (Starfield: three number fields after the date, "_73_1_4")
		std::string lowExt = a_save.extension().string();
		for (auto& c : lowExt) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		if (lowExt == ".sfs") {
			// Starfield (Starfield.exe 1.16.244, save name parser 0x1418365c0): the name is split at '_'; the LAST field is the name
			// format (1..4) and decides how many fields there must be (format 4: 7 or 8), the date field must be exactly 14
			// characters (0x141836c5c: else the date is not taken from the name), and the first field is "Save" / "Autosave" /
			// "Quicksave" / "Exitsave" (_strnicmp) followed by the save number read with strtoul (no end check: letters after the
			// digits are ignored). So the tag goes right after the save number: "Save1471cleaned_2C1EE8CF_..._73_1_4.sfs"
			// keeps every field the game reads. Other names get "_<tag>" at the end (the game does not parse them).
			const auto us = s.find('_');
			std::size_t pre = 0;
			for (const char* x : { "Autosave", "Quicksave", "Exitsave", "Save" }) {
				const std::size_t n = std::strlen(x);
				if (s.size() > n && std::equal(x, x + n, s.begin(), [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); })) {
					pre = n;
					break;
				}
			}
			std::size_t digitsEnd = pre;
			while (pre && digitsEnd < s.size() && std::isdigit(static_cast<unsigned char>(s[digitsEnd]))) {
				++digitsEnd;
			}
			const bool sfName = pre && digitsEnd > pre && us != std::string::npos && digitsEnd <= us;
			auto makeSF = [&](int a_n) {
				const auto t = tag + (a_n > 1 ? std::to_string(a_n) : std::string());
				const auto name = sfName ? s.substr(0, digitsEnd) + t + s.substr(us) : s + "_" + t;  // an earlier tag after the number is replaced
				auto       p = a_save;
				p.replace_filename(std::filesystem::path(std::u8string(name.begin(), name.end()) + u8".sfs"));
				return p;
			};
			auto            p = makeSF(1);
			std::error_code ec;
			for (int n = 2; a_unique && std::filesystem::exists(p, ec) && n < 1000; ++n) {
				p = makeSF(n);
			}
			return p;
		}
		const int   wantFields = 2;
		std::size_t tail = s.size();
		int         fields = 0;
		while (fields < wantFields && tail > 0) {
			const auto us = s.rfind('_', tail - 1);
			if (us == std::string::npos) {
				break;
			}
			bool digits = us + 1 < tail;
			for (std::size_t i = us + 1; i < tail; ++i) {
				digits = digits && std::isdigit(static_cast<unsigned char>(s[i]));
			}
			if (!digits) {
				break;
			}
			tail = us;
			++fields;
		}
		std::string head, rest;  // head: up to and with the date; rest: "_<level>_<n>"
		bool        gameName = false;
		if (fields == wantFields && s.rfind("Save", 0) == 0) {
			const auto us = s.rfind('_', tail - 1);
			if (us != std::string::npos && tail - us - 1 >= 14) {
				const auto date = s.substr(us + 1, 14);
				if (std::all_of(date.begin(), date.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
					head = s.substr(0, us + 1 + 14);  // an earlier tag after the date is replaced
					rest = s.substr(tail);
					gameName = true;
				}
			}
		}
		auto make = [&](int a_n) {
			const auto t = tag + (a_n > 1 ? std::to_string(a_n) : std::string());
			const auto name = gameName ? head + t + rest : s + "_" + t;
			auto       p = a_save;
			auto ext = a_save.extension().string();
			for (auto& c : ext) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			p.replace_filename(std::filesystem::path(std::u8string(name.begin(), name.end()) + (ext == ".fos" ? u8".fos" : ext == ".sfs" ? u8".sfs" : u8".ess")));
			return p;
		};
		auto p = make(1);
		std::error_code ec;
		for (int n = 2; a_unique && std::filesystem::exists(p, ec) && n < 1000; ++n) {
			p = make(n);
		}
		return p;
	}
}
