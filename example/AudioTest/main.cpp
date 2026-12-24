#include <audio/AudioClipCache.h>
#include <audio/AudioService.h>
#include <audio/ListenerRoom.h>
#include <assets/audio_clip/AudioClipAssetLoader.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <core/assets/AssetLease.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/ConsoleLogSink.h>
#include <core/logging/LoggingProvider.h>
#include <platform/SdlVideoService.h>
#include <platform/SdlWindowService.h>
#include <platform/WindowCreateInfo.h>

#ifdef SENCHA_ENABLE_COOK
#include <assets/cook/AudioCook.h>
#include <assets/cook/ImportOnDemand.h>
#endif

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <cstdio>

static constexpr const char* kSoundPath  = "asset://sampleSound.wav";
static constexpr const char* kBusName    = "Sfx";
static constexpr float       kVolumeStep = 0.1f;
static constexpr float       kVolumeMin  = 0.0f;
static constexpr float       kVolumeMax  = 1.0f;

struct NamedSurroundings
{
    const char*          Name;
    AcousticSurroundings Around;
};

// What AcousticSurvey measures in places like these.
static constexpr std::array kRooms{
    NamedSurroundings{ "open ground", {} },
    NamedSurroundings{ "a room, 6 by 6 m", { .MetresBetween = 3.0f, .OpenShare = 0.0f } },
    NamedSurroundings{ "the same room, tiled", { .MetresBetween = 3.0f, .OpenShare = 0.0f, .Absorbs = 0.03f, .AbsorbsHighs = 0.05f } },
    NamedSurroundings{ "the same room, with carpet and curtains", { .MetresBetween = 3.0f, .OpenShare = 0.0f, .Absorbs = 0.3f, .AbsorbsHighs = 0.6f } },
    NamedSurroundings{ "a yard without a roof", { .MetresBetween = 4.5f, .OpenShare = 0.4f } },
    NamedSurroundings{ "a hangar", { .MetresBetween = 14.0f, .OpenShare = 0.0f } },
    NamedSurroundings{ "a corridor, 50 m long", { .MetresBetween = 2.3f, .OpenShare = 0.0f, .EchoMetres = 48.0f, .EchoSquareMetres = 5.0f } },
};

int main()
{
    // -- Logging -------------------------------------------------------
    LoggingProvider logging;
    logging.AddSink<ConsoleLogSink>();

    // -- Window (required for keyboard events to be delivered by the OS) --
    SdlVideoService  video(logging);
    SdlWindowService windows(logging, video);

    WindowCreateInfo windowInfo;
    windowInfo.Title      = "Audio Test";
    windowInfo.Width      = 480;
    windowInfo.Height     = 120;
    windowInfo.GraphicsApi = WindowGraphicsApi::None;
    windows.CreateWindow(windowInfo);

    // -- Audio services ------------------------------------------------
    EngineAudioConfig audioConfig;
    {
        EngineAudioBusConfig sfx;
        sfx.Name        = kBusName;
        sfx.MaxVoices   = 1;
        sfx.Volume      = 1.0f;
        sfx.StealPolicy = VoiceStealPolicy::StealOldest;
        sfx.Rings       = true;
        audioConfig.Buses.push_back(std::move(sfx));
    }

    AudioClipCache clipCache(logging);
    AudioService   audio(logging, audioConfig);

    if (!audio.IsValid())
    {
        std::fprintf(stderr, "AudioService failed to initialize.\n");
        return 1;
    }

    // -- Asset front door (docs/assets/pipeline.md, Stage 4d) -----------
    // The WAV source under assets/ cooks to .sclip via import-on-demand
    // and registers under its virtual path; the clip then loads through
    // AssetSystem like every other asset type.
    AssetRegistry        registry(logging);
    AssetSystem          assets(logging, registry);
    AudioClipAssetLoader clipLoader(logging, &clipCache);
    RegisterAssetKind(assets, AssetType::Audio, clipLoader, &clipCache);

#ifdef SENCHA_ENABLE_COOK
    {
        AudioClipImporter audioImporter;
        AssetImporterRegistry importers;
        importers.Register(audioImporter);
        (void)ImportAssetsOnDemand("assets", importers, logging);
    }
#endif

    (void)MountContentRoot(ResolveContentRoot("assets"), registry, assets.Kinds(), logging);

    // -- Load clip -----------------------------------------------------
    const AssetLease clipLease = assets.LoadLease(kSoundPath, AssetType::Audio);
    if (!clipLease.IsValid())
    {
        std::fprintf(stderr, "Failed to load '%s'.\n", kSoundPath);
        return 1;
    }
    const AudioClipHandle clip = AudioClipHandle::FromToken(clipLease.OpaqueToken());

    std::printf("Audio test running.\n");
    std::printf("  Space      — play sound\n");
    std::printf("  R          — go to the next room\n");
    std::printf("  Up arrow   — volume up\n");
    std::printf("  Down arrow — volume down\n");
    std::printf("  Escape     — quit\n\n");

    // -- Event loop ----------------------------------------------------
    const SdlWindowService::WindowId primaryId = windows.GetPrimaryWindowId();
    bool running = true;
    std::size_t room = 0;

    while (running)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            windows.HandleEvent(event);

            if (event.type == SDL_EVENT_QUIT)
            {
                running = false;
                break;
            }

            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
            {
                switch (event.key.scancode)
                {
                case SDL_SCANCODE_ESCAPE:
                    running = false;
                    break;

                case SDL_SCANCODE_SPACE:
                {
                    if (const std::shared_ptr<const AudioClip> pcm = clipCache.Share(clip))
                    {
                        PlayParams params;
                        params.Bus = kBusName;
                        params.RoomShare = params.Gain;
                        [[maybe_unused]] VoiceId voice = audio.Play(AudioClipKey{SlotIndex(clip)}, pcm, params);
                    }
                    break;
                }

                case SDL_SCANCODE_R:
                    room = (room + 1) % kRooms.size();
                    audio.SetRoom(RoomSoundOf(kRooms[room].Around));
                    std::printf("In %s\n", kRooms[room].Name);
                    break;

                case SDL_SCANCODE_UP:
                {
                    float vol = audio.GetBusVolume(kBusName);
                    vol = SDL_min(kVolumeMax, vol + kVolumeStep);
                    audio.SetBusVolume(kBusName, vol);
                    std::printf("Volume: %.0f%%\n", vol * 100.0f);
                    break;
                }

                case SDL_SCANCODE_DOWN:
                {
                    float vol = audio.GetBusVolume(kBusName);
                    vol = SDL_max(kVolumeMin, vol - kVolumeStep);
                    audio.SetBusVolume(kBusName, vol);
                    std::printf("Volume: %.0f%%\n", vol * 100.0f);
                    break;
                }

                default:
                    break;
                }
            }
        }

        if (windows.IsCloseRequested(primaryId))
            running = false;

        audio.Tick();
        SDL_Delay(16);
    }

    return 0;
}
