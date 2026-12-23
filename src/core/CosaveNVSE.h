// ReSaver++ - C++ port of ReSaver (FallrimTools) by Mark Fairchild, Apache License 2.0.
// The .nvse co-save that the New Vegas Script Extender writes next to a .fos save. Layout from xNVSE's own writer
// (github.com/xNVSE/NVSE, nvse/nvse/Serialization.cpp, HandleSaveGame): no compression;
//   header: u32 'NVSE', u32 format version (1), u16 NVSE version, u16 NVSE minor version, u32 game version, u32 plugins
//   per plugin: u32 opcode base (0x1400 = NVSE itself), u32 chunks, u32 length (its chunks, headers included)
//   per chunk: u32 type, u32 version, u32 length, data
// A plugin is known only by its opcode base (the range it registered its script functions in); the names come from
// the GECK wiki's "NVSE Opcode Base" table.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace ess::nvse
{
	struct Chunk
	{
		std::uint32_t             type = 0, version = 0;
		std::vector<std::uint8_t> data;
	};
	struct Plugin
	{
		std::uint32_t      opcodeBase = 0;
		std::vector<Chunk> chunks;
		std::size_t        size() const;
	};
	struct Cosave
	{
		std::uint32_t       formatVersion = 0;
		std::uint16_t       nvseVersion = 0, nvseMinor = 0;
		std::uint32_t       gameVersion = 0;
		std::vector<Plugin> plugins;
	};
	// throws std::runtime_error when the file is not one
	Cosave                    Read(const std::vector<std::uint8_t>& a_file);
	std::vector<std::uint8_t> Write(const Cosave& a_cosave);
	// the plugin that owns this opcode base ("" when not in the table)
	std::string               PluginName(std::uint32_t a_opcodeBase);
	std::string               TypeText(std::uint32_t a_type);  // 'ABCD' as text when printable
}
