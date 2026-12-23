#include "PCH.h"
#include "Game.h"
#include "NVSE.h"
#include "Protocol.h"
#include "Rescue.h"
#include "Server.h"
#include "Settings.h"

// ReSaverHelper for Fallout New Vegas: an xNVSE plugin (32-bit) for 1.4.0.525. Same pipe and command format as the
// Skyrim and Fallout 4 helpers; it lets ReSaver Plus finish a Transplant in the running game.

namespace
{
	nvse::PluginHandle             g_handle = nvse::kPluginHandle_Invalid;
	nvse::NVSEMessagingInterface*  g_messaging = nullptr;
	bool                           g_started = false;

	void OnMessage(nvse::NVSEMessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}
		using M = nvse::NVSEMessagingInterface;
		switch (a_msg->type) {
		case M::kMessage_MainGameLoop:
			Game::OnMainLoop();
			break;
		case M::kMessage_DeferredInit:
			if (!g_started) {  // the game's data has loaded
				g_started = true;
				Server::Start();
				Rescue::StartHotkey();
			}
			break;
		case M::kMessage_PreLoadGame:
		case M::kMessage_ExitToMainMenu:
			Game::SetInGame(false);
			break;
		case M::kMessage_PostLoadGame:
			Game::SetInGame(a_msg->data != nullptr);  // true when the load succeeded
			break;
		case M::kMessage_NewGame:
			Game::SetInGame(true);
			break;
		default:
			break;
		}
	}
}

extern "C"
{
	__declspec(dllexport) bool NVSEPlugin_Query(const nvse::NVSEInterface* a_nvse, nvse::PluginInfo* a_info)
	{
		a_info->infoVersion = nvse::PluginInfo::kInfoVersion;
		a_info->name = "ReSaverHelper";
		a_info->version = proto::kHelperVersion;
		return !a_nvse->isEditor && a_nvse->runtimeVersion == nvse::kRuntime_1_4_0_525;
	}

	__declspec(dllexport) bool NVSEPlugin_Load(const nvse::NVSEInterface* a_nvse)
	{
		rshlog::Open();
		spdlog::info("ReSaverHelper for Fallout New Vegas, version {} - NVSE {:08X}, game {:08X}", proto::kHelperVersion, a_nvse->nvseVersion,
			a_nvse->runtimeVersion);
		if (a_nvse->isEditor) {
			return false;
		}
		g_handle = a_nvse->GetPluginHandle();
		Settings::Load();
		if (!Game::Init(a_nvse)) {
			spdlog::error("the helper does not start (see above)");
			return false;
		}
		g_messaging = static_cast<nvse::NVSEMessagingInterface*>(a_nvse->QueryInterface(nvse::kInterface_Messaging));
		if (!g_messaging || g_messaging->interfaceVersion < 4) {
			spdlog::error("xNVSE's messaging (version 4 or later) is not available: install xNVSE 6 or later");
			return false;
		}
		if (!g_messaging->RegisterListener(g_handle, "NVSE", OnMessage)) {
			spdlog::error("could not listen to xNVSE's messages; the helper cannot start");
			return false;
		}
		spdlog::info("Fallout New Vegas {}", Game::GameVersion());
		return true;
	}
}
