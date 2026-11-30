#pragma once

#include "../Module.h"
#include <SDL3/SDL.h>
#include <vector>
#include <string>

#define DEFAULT_MUSIC_FADE_TIME 2.0f

class Audio : public Module
{
public:

    Audio();
    virtual ~Audio();

    bool Awake() override;
    bool Update(float dt) override;
    bool CleanUp() override;

    // Música en bucle desde un WAV
    bool PlayMusic(const char* path, float fadeTime = DEFAULT_MUSIC_FADE_TIME);

    // Carga un WAV en memoria y devuelve su id (desde 1; 0 = error)
    int LoadFx(const char* path);

    // Reproduce un WAV ya cargado; repeat = repeticiones extra
    bool PlayFx(int fx, int repeat = 0);

    // Volumen
    void SetMusicVolume(float volume); // 0.0f - 1.0f
    void SetSFXVolume(float volume);   // 0.0f - 1.0f

    float GetMusicVolume() const { return music_volume_; }
    float GetSFXVolume()   const { return sfx_volume_; }

    void StopFx(int id);
    void StopMusic();
    void StopAllFx();

private:

    struct SoundData {
        SDL_AudioSpec spec{};  // formato del fichero
        Uint8* buf{ nullptr };
        Uint32 len{ 0 };  // bytes
    };

    // Dispositivo y su formato de salida
    SDL_AudioDeviceID device_{ 0 };
    SDL_AudioSpec     device_spec_{};

    // Streams
    SDL_AudioStream* music_stream_{ nullptr }; // uno solo, para la música

    // Sonidos cargados
    SoundData music_data_{};
    std::vector<SoundData> sfx_; // fuera de la clase se indexa desde 1
    static const int MAX_SFX_STREAMS = 16; // máximo de sonidos simultáneos
    SDL_AudioStream* sfx_pool_[MAX_SFX_STREAMS];
    int sfx_playing_[MAX_SFX_STREAMS];


    // Volumen
    float music_volume_ = 1.0f; // 0 = silencio, 1 = máximo
    float sfx_volume_ = 1.0f;

    bool LoadWavFile(const char* path, SoundData& out);
    void FreeSound(SoundData& s);
    bool EnsureDeviceOpen();
    bool EnsureStreams();
    std::string currentMusicPath = "";
};