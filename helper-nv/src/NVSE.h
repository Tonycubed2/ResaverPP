#pragma once
// The parts of xNVSE's plugin API (nvse/PluginAPI.h) this helper uses, declared here so it builds without the
// xNVSE sources. 32-bit: Fallout New Vegas 1.4.0.525 is a 32-bit game. Every pointer and UInt32 is 4 bytes.

#include <cstdint>

namespace nvse
{
	using PluginHandle = std::uint32_t;
	inline constexpr PluginHandle kPluginHandle_Invalid = 0xFFFFFFFF;

	enum : std::uint32_t
	{
		kInterface_Serialization = 0,
		kInterface_Console,
		kInterface_Messaging,
	};

	// nvse_version.h: MAKE_NEW_VEGAS_VERSION(4, 0, 525) = 1.4.0.525 (the only runtime xNVSE supports)
	inline constexpr std::uint32_t kRuntime_1_4_0_525 = 0x040020D0;

	struct NVSEInterface
	{
		std::uint32_t nvseVersion;
		std::uint32_t runtimeVersion;
		std::uint32_t editorVersion;
		std::uint32_t isEditor;
		bool (*RegisterCommand)(void* a_info);
		void (*SetOpcodeBase)(std::uint32_t a_opcode);
		void* (*QueryInterface)(std::uint32_t a_id);
		PluginHandle (*GetPluginHandle)();
		// (more after this: not used)
	};

	struct PluginInfo
	{
		enum
		{
			kInfoVersion = 1
		};
		std::uint32_t infoVersion;
		const char*   name;
		std::uint32_t version;
	};

	struct NVSEConsoleInterface
	{
		std::uint32_t version;  // 3 in xNVSE
		bool (*RunScriptLine)(const char* a_line, void* a_ref);
		bool (*RunScriptLine2)(const char* a_line, void* a_callingRef, bool a_suppressOutput);  // version 3+
	};

	struct NVSEMessagingInterface
	{
		struct Message
		{
			const char*   sender;
			std::uint32_t type;
			std::uint32_t dataLen;
			void*         data;
		};
		using EventCallback = void (*)(Message* a_msg);

		// xNVSE's numbering (PluginAPI.h)
		enum : std::uint32_t
		{
			kMessage_PostLoad = 0,
			kMessage_ExitGame = 1,
			kMessage_ExitToMainMenu = 2,
			kMessage_LoadGame = 3,
			kMessage_SaveGame = 4,
			kMessage_PreLoadGame = 6,
			kMessage_PostLoadGame = 8,  // data: bool, true when the load succeeded
			kMessage_NewGame = 14,
			kMessage_DeferredInit = 18,
			kMessage_MainGameLoop = 20,  // every frame, on the game's main thread (xNVSE, messaging version 4)
		};

		std::uint32_t interfaceVersion;
		bool (*RegisterListener)(PluginHandle a_listener, const char* a_sender, EventCallback a_handler);
		bool (*Dispatch)(PluginHandle a_sender, std::uint32_t a_type, void* a_data, std::uint32_t a_dataLen, const char* a_receiver);
	};
}
