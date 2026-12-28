// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// Fallout New Vegas .fos saves (magic "FO3SAVEGAME").
//
// Layout checked on 19 saves (1.4.0.525, form version 27), every count and offset landing exactly:
//   header: magic, u32 header size (from after it to the screenshot), u32 version '|', language[64] '|',
//           u32 width '|', u32 height '|', u32 save number '|', name, karma title, u32 level '|', location, play time
//           (strings: u16 length '|' chars '|'); then the screenshot, RGB, width*height*3
//   body (never compressed): u8 form version, u32 plugin block size, { u8 count '|', count * string }
//           file location table: u32 form ID array offset, unknown table 3 offset, global data 1 offset, change forms
//           offset, global data 2 offset, global data 1 count, global data 2 count, change form count (then padding)
//           global data: u32 type, u32 length, data;  change forms: refID(3), u32 flags, u8 type (high 2 bits: width
//           of the ONE length that follows; no uncompressed length), u8 version, length, data
//           then the form ID array (u32 count, u32[]), visited worldspaces (u32 count, u32[]), unknown table 3 to the end
// Offsets count from the start of the file. No Papyrus. Unknown parts are kept as raw bytes.
#include "Save.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace ess
{
	const char* ChangeFormTypeNameFNV(std::uint8_t a_code)
	{
		static const char* const kNames[] = {
			"REFR", "ACHR", "ACRE", "PMIS", "PGRE", "PBEA", "PFLA", "CELL", "INFO", "QUST", "NPC_", "CREA", "ACTI", "TACT",
			"TERM", "ARMO", "BOOK", "CLOT", "CONT", "DOOR", "INGR", "LIGH", "MISC", "STAT", "MSTT", "FURN", "WEAP", "AMMO",
			"KEYM", "ALCH", "IDLM", "NOTE", "ECZN", "CLAS", "FACT", "PACK", "NAVM", "FLST", "LVLC", "LVLN", "LVLI", "WATR",
			"IMOD", "REPU", "PCBE", "RCPE", "RCCT", "CHIP", "CSNO", "LSCT", "CHAL", "AMEF", "CCRD", "CMNY", "CDCK"
		};
		return a_code < std::size(kNames) ? kNames[a_code] : "?";
	}

	namespace
	{
		void Bar(Reader& r)
		{
			if (r.u8() != '|') {
				throw FormatError("missing '|' delimiter", r.pos() - 1);
			}
		}
		std::string BarString(Reader& r)
		{
			const auto n = r.u16();
			Bar(r);
			r.need(n);
			std::string s(reinterpret_cast<const char*>(r.here()), n);
			r.seek(r.pos() + n);
			Bar(r);
			return s;
		}
		void BarString(Writer& w, const std::string& s)
		{
			if (s.size() > 0xFFFF) {
				throw std::runtime_error("string too long for the save format");
			}
			w.u16(static_cast<std::uint16_t>(s.size()));
			w.u8('|');
			w.raw(s.data(), s.size());
			w.u8('|');
		}
		std::vector<std::uint8_t> Gap(Reader& r, std::size_t a_to, const char* a_what)
		{
			if (a_to < r.pos()) {
				throw FormatError(std::string(a_what) + " starts inside the part before it", r.pos());
			}
			return r.bytes(a_to - r.pos());
		}
		GlobalData ReadGlobal(Reader& r)
		{
			GlobalData g;
			g.type = r.u32();
			const auto n = r.u32();
			g.raw = r.bytes(n);
			return g;
		}
		void WriteGlobal(Writer& w, const GlobalData& g)
		{
			w.u32(g.type);
			w.u32(static_cast<std::uint32_t>(g.raw.size()));
			w.bytes(g.raw);
		}
	}

	void ReadHeaderFNV(Reader& r, Header& h, std::vector<std::string>* a_problems)
	{
		if (r.remaining() < 15 || std::memcmp(r.here(), "FO3SAVEGAME", 11) != 0) {
			throw FormatError("not a Fallout New Vegas save (bad magic)", r.pos());
		}
		h.magic = "FO3SAVEGAME";
		r.seek(r.pos() + 11);
		const auto headerSize = r.u32();
		const auto start = r.pos();
		r.need(headerSize);
		h.fnvRaw.assign(r.here(), r.here() + headerSize);
		{
			Reader hr(h.fnvRaw.data(), h.fnvRaw.size());
			h.version = hr.u32();
			Bar(hr);
			hr.need(64);
			h.fnvLanguage.assign(reinterpret_cast<const char*>(hr.here()), strnlen(reinterpret_cast<const char*>(hr.here()), 64));
			hr.seek(hr.pos() + 64);
			Bar(hr);
			h.shotWidth = hr.u32();
			Bar(hr);
			h.shotHeight = hr.u32();
			Bar(hr);
			h.saveNumber = hr.u32();
			Bar(hr);
			h.playerName = BarString(hr);
			h.fnvKarma = BarString(hr);
			h.playerLevel = hr.u32();
			Bar(hr);
			h.location = BarString(hr);
			h.gameDate = BarString(hr);  // play time, "hhh.mm.ss"
			if (hr.remaining() && a_problems) {
				a_problems->push_back(std::to_string(hr.remaining()) + " unknown byte(s) at the end of the header (kept)");
			}
		}
		if (h.shotWidth > 4096 || h.shotHeight > 4096) {
			throw FormatError("screenshot size out of range", start);
		}
		r.seek(start + headerSize);
		h.compression = Compression::kNone;
		h.screenshot = r.bytes(static_cast<std::size_t>(h.shotWidth) * h.shotHeight * 3);
	}

	std::unique_ptr<SaveFile> SaveFile::loadFNV(const std::filesystem::path& a_path, const std::vector<std::uint8_t>& a_file, const char*& a_stage)
	{
		auto save = std::make_unique<SaveFile>();
		save->path = a_path;
		save->originalBodySize = a_file.size();
		auto&  h = save->header;
		Reader r(a_file.data(), a_file.size());

		a_stage = "the header";
		ReadHeaderFNV(r, h, &save->problems);

		a_stage = "the plugin list";
		save->formVersion = r.u8();
		{
			const auto infoSize = r.u32();
			const auto end = r.pos() + infoSize;
			r.need(infoSize);
			const auto n = r.u8();
			Bar(r);
			for (unsigned i = 0; i < n; ++i) {
				save->plugins.full.push_back(BarString(r));
			}
			if (r.pos() != end) {
				throw FormatError("the plugin list does not fill its block", r.pos());
			}
		}

		a_stage = "the file location table";
		auto& t = save->flt;
		const auto fltStart = r.pos();
		t.formIDArrayCountOffset = r.u32();
		t.unknownTable3Offset = r.u32();
		t.table1Offset = r.u32();
		t.changeFormsOffset = r.u32();
		t.table2Offset = r.u32();
		t.table1Count = r.u32();
		t.table2Count = r.u32();
		t.changeFormCount = r.u32();
		(void)fltStart;
		save->fnv.afterFLT = Gap(r, t.table1Offset, "global data 1");

		a_stage = "global data 1";
		for (std::uint32_t i = 0; i < t.table1Count; ++i) {
			save->table1.push_back(ReadGlobal(r));
		}
		save->fnv.afterTable1 = Gap(r, t.changeFormsOffset, "the change forms");

		a_stage = "the change forms";
		save->changeForms.reserve(t.changeFormCount);
		for (std::uint32_t i = 0; i < t.changeFormCount; ++i) {
			ChangeForm cf;
			cf.refID = RefID::read(r);
			cf.changeFlags = r.u32();
			cf.typeField = r.u8();
			cf.version = r.u8();
			switch (cf.typeField >> 6) {
			case 0: cf.length1 = r.u8(); break;
			case 1: cf.length1 = r.u16(); break;
			case 2: cf.length1 = r.u32(); break;
			default: throw FormatError("bad change form length width", r.pos());
			}
			cf.data = r.bytes(cf.length1);
			save->changeForms.push_back(std::move(cf));
		}
		save->fnv.afterChangeForms = Gap(r, t.table2Offset, "global data 2");

		a_stage = "global data 2";
		for (std::uint32_t i = 0; i < t.table2Count; ++i) {
			save->table2.push_back(ReadGlobal(r));
		}
		save->fnv.afterTable2 = Gap(r, t.formIDArrayCountOffset, "the form ID array");

		a_stage = "the form ID array";
		{
			const auto n = r.u32();
			r.need(static_cast<std::size_t>(n) * 4);
			save->formIDs.resize(n);
			std::memcpy(save->formIDs.data(), r.here(), static_cast<std::size_t>(n) * 4);
			r.seek(r.pos() + static_cast<std::size_t>(n) * 4);
		}
		a_stage = "the visited worldspaces";
		{
			const auto n = r.u32();
			r.need(static_cast<std::size_t>(n) * 4);
			save->visitedWorldspaces.resize(n);
			std::memcpy(save->visitedWorldspaces.data(), r.here(), static_cast<std::size_t>(n) * 4);
			r.seek(r.pos() + static_cast<std::size_t>(n) * 4);
		}
		save->fnv.afterWorldspaces = Gap(r, t.unknownTable3Offset, "unknown table 3");
		a_stage = "unknown table 3";
		save->unknown3 = r.bytes(r.remaining());

		// an NVSE co-save next to it, kept as it is
		{
			std::error_code ec;
			auto            co = a_path;
			co.replace_extension(".nvse");
			if (std::filesystem::is_regular_file(co, ec)) {
				std::ifstream f(co, std::ios::binary);
				save->cosave.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
			}
		}
		// an empty stand-in for the Papyrus section New Vegas saves do not have, so that the script views show nothing
		// rather than every caller having to ask; it is never written (BuildFNV writes no global data 3)
		{
			GlobalData g;
			g.type = 1001;
			g.papyrus = std::make_unique<Papyrus>();
			save->table3.push_back(std::move(g));
		}
		save->reindexChangeForms();
		return save;
	}

	std::vector<std::uint8_t> BuildFNV(const SaveFile& s)
	{
		Writer w;
		s.header.write(w);
		w.u8(s.formVersion);
		{
			if (s.plugins.full.size() > 0xFF) {
				throw std::runtime_error("too many plugins for the save format");
			}
			Writer pw;
			pw.u8(static_cast<std::uint8_t>(s.plugins.full.size()));
			pw.u8('|');
			for (const auto& p : s.plugins.full) {
				BarString(pw, p);
			}
			w.u32(static_cast<std::uint32_t>(pw.size()));
			w.bytes(pw.buf);
		}
		const auto fltAt = w.size();
		for (int i = 0; i < 8; ++i) {
			w.u32(0);
		}
		w.bytes(s.fnv.afterFLT);
		const auto t1 = w.size();
		for (const auto& g : s.table1) {
			WriteGlobal(w, g);
		}
		w.bytes(s.fnv.afterTable1);
		const auto cfo = w.size();
		for (const auto& cf : s.changeForms) {
			cf.refID.write(w);
			w.u32(cf.changeFlags);
			const auto n = cf.data.size();
			const std::uint8_t width = n <= 0xFF && (cf.typeField >> 6) == 0 ? 0 : n <= 0xFFFF && (cf.typeField >> 6) <= 1 ? 1 : 2;
			w.u8(static_cast<std::uint8_t>((cf.typeField & 0x3F) | (width << 6)));
			w.u8(cf.version);
			if (width == 0) {
				w.u8(static_cast<std::uint8_t>(n));
			} else if (width == 1) {
				w.u16(static_cast<std::uint16_t>(n));
			} else {
				w.u32(static_cast<std::uint32_t>(n));
			}
			w.bytes(cf.data);
		}
		w.bytes(s.fnv.afterChangeForms);
		const auto t2 = w.size();
		for (const auto& g : s.table2) {
			WriteGlobal(w, g);
		}
		w.bytes(s.fnv.afterTable2);
		const auto fid = w.size();
		w.u32(static_cast<std::uint32_t>(s.formIDs.size()));
		w.raw(s.formIDs.data(), s.formIDs.size() * 4);
		w.u32(static_cast<std::uint32_t>(s.visitedWorldspaces.size()));
		w.raw(s.visitedWorldspaces.data(), s.visitedWorldspaces.size() * 4);
		w.bytes(s.fnv.afterWorldspaces);
		const auto u3 = w.size();
		w.bytes(s.unknown3);

		auto at = [&](int i, std::size_t v) { w.patch32(fltAt + i * 4, static_cast<std::uint32_t>(v)); };
		at(0, fid);
		at(1, u3);
		at(2, t1);
		at(3, cfo);
		at(4, t2);
		at(5, s.table1.size());
		at(6, s.table2.size());
		at(7, s.changeForms.size());
		return std::move(w.buf);
	}

	// (132) the plugin list alone (the gallery's smart filter): as loadFNV reads it
	bool ReadSavePluginsFNV(const std::vector<std::uint8_t>& a_file, PluginInfo& a_out)
	{
		a_out = PluginInfo{};
		try {
			Reader r(a_file.data(), a_file.size());
			Header h;
			ReadHeaderFNV(r, h);
			r.u8();
			const auto infoSize = r.u32();
			const auto end = r.pos() + infoSize;
			r.need(infoSize);
			const auto n = r.u8();
			Bar(r);
			for (unsigned i = 0; i < n; ++i) {
				a_out.full.push_back(BarString(r));
			}
			if (r.pos() == end) {
				return true;
			}
		} catch (...) {
		}
		a_out = PluginInfo{};
		return false;
	}
}
