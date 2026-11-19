#include "CKAll.h"
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <stdexcept>

static const CKGUID manager_guid(0x722b0c51, 0x17a348fa);

static void require(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

static bool saw(CKContext *context, const char *event) {
    auto *messages = context->GetMessageManager();
    for (int i = 0; i < messages->GetMessageTypeCount(); i++) {
        const char *name = messages->GetMessageTypeName(i);
        if (name && std::strcmp(name, event) == 0) return true;
    }
    return false;
}

static SDL_JoystickID attach_pad(const char *name) {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = 2;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_SOUTH) | (1u << SDL_GAMEPAD_BUTTON_EAST);
    desc.name = name;
    return SDL_AttachVirtualJoystick(&desc);
}

static void virtual_gamepad_reconnect(CKContext *context) {
    int existing = 0;
    SDL_free(SDL_GetGamepads(&existing));
    if (existing != 0) {
        std::puts("SKIP virtual controller layout with existing controllers");
        return;
    }
    auto *input = static_cast<CKInputManager *>(context->GetManagerByGuid(INPUT_MANAGER_GUID));
    SDL_JoystickID a = attach_pad("First"), b = attach_pad("Second");
    require(a && b && input, "attach two virtual controllers to loaded input manager");
    SDL_PumpEvents();
    require(context->Process() == CK_OK && input->IsJoystickAttached(0) && input->IsJoystickAttached(1),
            "publish two controller slots");
    auto *second = SDL_GetJoystickFromID(b);
    require(second && SDL_SetJoystickVirtualAxis(second, SDL_GAMEPAD_AXIS_LEFTX, 32767) &&
            SDL_SetJoystickVirtualButton(second, 1, true), "sample the second controller");
    SDL_PumpEvents();
    require(context->Process() == CK_OK && input->GetJoystickButtonsState(1) == 2u, "mapped button in slot one");
    VxVector position;
    input->GetJoystickPosition(1, &position);
    require(position.x == 1.0f, "normalized horizontal axis");
    require(context->Pause() == CK_OK && SDL_DetachVirtualJoystick(a), "unplug while paused");
    SDL_PumpEvents();
    require(context->Play() == CK_OK && context->Process() == CK_OK && input->IsJoystickAttached(0) &&
            !input->IsJoystickAttached(1) && input->GetJoystickButtonsState(0) == 2u, "resume with compacted slots");
    SDL_JoystickID reconnected = attach_pad("First");
    require(reconnected && reconnected != a, "reconnect with new ID");
    SDL_PumpEvents();
    require(context->Process() == CK_OK && input->IsJoystickAttached(1) &&
            input->GetJoystickButtonsState(1) == 0u, "fresh sample in reconnected slot");
    require(SDL_DetachVirtualJoystick(reconnected) && SDL_DetachVirtualJoystick(b), "detach test sources");
}

int main(int argc, char **argv) {
    const bool system_audio = argc == 5 && std::strcmp(argv[4], "--system-audio") == 0;
    if (argc != 4 && !system_audio) return 2;
    if (!system_audio) SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    CKContext *first = nullptr;
    CKContext *second = nullptr;
    CKContext *reloaded = nullptr;
    if (CKStartUp() != CK_OK) return 1;
    int status = 0;
    try {
        require(CKCreateContext(&first, nullptr, 0, 0) == CK_OK, "create context before loading");
        auto *plugins = CKGetPluginManager();
        for (int i = 1; i < 4; i++) {
            if (plugins->RegisterPlugin(argv[i]) != CK_OK) throw std::runtime_error(argv[i]);
            require(plugins->RegisterPlugin(argv[i]) == CKERR_ALREADYPRESENT, "duplicate path is not loaded twice");
        }
        require(first->GetManagerByGuid(manager_guid) && saw(first, "AuditPlugin.Init") &&
                first->GetManagerByGuid(INPUT_MANAGER_GUID) && first->GetManagerByGuid(SOUND_MANAGER_GUID),
                "libraries install providers in existing context");
        require(CKCreateContext(&second, nullptr, 0, 0) == CK_OK &&
                second->GetManagerByGuid(manager_guid) && saw(second, "AuditPlugin.Init") &&
                second->GetManagerByGuid(INPUT_MANAGER_GUID) && second->GetManagerByGuid(SOUND_MANAGER_GUID),
                "libraries install providers in subsequent context");
        auto *level = static_cast<CKLevel *>(first->CreateObject(CKCID_LEVEL));
        require(level != nullptr, "create level for processing");
        first->SetCurrentLevel(level);
        require(first->Play() == CK_OK && first->Process() == CK_OK && saw(first, "AuditPlugin.Frame") &&
                !saw(second, "AuditPlugin.Frame"), "frame callback stays in its context");
        virtual_gamepad_reconnect(first);

        auto *audio = static_cast<CKSoundManager *>(first->GetManagerByGuid(SOUND_MANAGER_GUID));
        require(audio->IsInitialized(), "loaded sound manager has playback");
        first->ActivateManager(audio, FALSE);
        require(!audio->IsInitialized(), "deactivation closes the logical playback device");
        first->ActivateManager(audio, TRUE);
        require(audio->IsInitialized(), "reactivation opens playback again");
        std::printf("PASS native playback reopens (%s)\n", SDL_GetCurrentAudioDriver());

        int index = -1;
        require(plugins->GetPluginDllInfo(argv[1], &index) && index >= 0, "find the external plugin");
        require(plugins->UnLoadPluginDll(index) == CK_OK &&
                !first->GetManagerByGuid(manager_guid) && !second->GetManagerByGuid(manager_guid) &&
                saw(first, "AuditPlugin.End") && saw(second, "AuditPlugin.End"), "unload exits both plugin instances");
        require(plugins->ReLoadPluginDll(index) == CK_OK &&
                !first->GetManagerByGuid(manager_guid) && !second->GetManagerByGuid(manager_guid),
                "reload restores descriptor without reinitializing existing contexts");
        require(CKCreateContext(&reloaded, nullptr, 0, 0) == CK_OK &&
                reloaded->GetManagerByGuid(manager_guid) && saw(reloaded, "AuditPlugin.Init"),
                "a subsequent context receives the reloaded manager");
        std::puts("PASS dynamic manager registration and unload");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Plugin audit failed: %s\n", error.what());
        status = 1;
    }
    if (reloaded) CKCloseContext(reloaded);
    if (second) CKCloseContext(second);
    if (first) CKCloseContext(first);
    CKShutdown();
    return status;
}
