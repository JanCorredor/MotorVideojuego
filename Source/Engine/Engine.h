#pragma once

#include <cstddef>
#include <memory>
#include <list>
#include <string>

#include "Module.h"
#include "../Utils/Timer.h"
#include "../Utils/PerfTimer.h"
#include "Time/GameClock.h"

// Forward Declarations
class Window;
class Input;
class Render;
class Audio;
class Scene;
class ModuleUI;
class TextureManager;
class ResourceManager;

// Rendimiento por frame. El historial es un ring buffer de tamaño fijo: ninguna asignación por frame.
struct PerformanceData
{
	static constexpr size_t HISTORY_CAPACITY = 100;
	float fpsHistory[HISTORY_CAPACITY] = { 0.0f };
	float msHistory[HISTORY_CAPACITY] = { 0.0f };
	size_t historyIndex = 0;   // siguiente posición a escribir (offset para PlotLines)

	float currentFps = 0.0f;
	float currentMs = 0.0f;

	float minFps = 0.0f;
	float maxFps = 0.0f;
	float avgFps = 0.0f;

	float minMs = 0.0f;
	float maxMs = 0.0f;
	float avgMs = 0.0f;

	size_t totalFrames = 0;
	float uptimeSeconds = 0.0f;

	// Memoria RAM del proceso
	size_t processMemoryMB = 0;
	size_t processPeakMemoryMB = 0;
	// Memoria privada (comprometida): a diferencia del working set, no baja si Windows saca páginas a disco
	size_t processPrivateMemoryMB = 0;
};

struct HardwareMetrics
{
	int cpuCores = 0;
	int systemRamMB = 0;
	int cpuCacheLineSize = 0;
	bool hasAVX = false;
	bool hasAVX2 = false;
	bool hasAVX512 = false;
	bool hasSSE = false;
	bool hasSSE2 = false;
	bool hasSSE3 = false;
	bool hasSSE41 = false;
	bool hasSSE42 = false;

	std::string gpuVendor;
	std::string gpuRenderer;
	std::string gpuVersion;
	std::string glslVersion;
	int maxTextureSize = 0;
	int maxViewportDims[2] = { 0, 0 };

	int vramTotalMB = 0;
	int vramAvailableMB = 0;

	std::string osPlatform;
	std::string sdlVersion;
	std::string openglVersion;
	std::string devilVersion;
	std::string assimpVersion;
	std::string imguiVersion;
};

class Engine
{
public:

	static Engine& GetInstance();

	void AddModule(std::shared_ptr<Module> module);

	// Ciclo de vida: los mismos pasos que Module, para todos los módulos en orden
	bool Awake();
	bool Start();
	bool Update(); // un frame completo
	bool CleanUp();

	float GetDt() const {
		return dt;
	}

	const PerformanceData& GetPerformanceData() const { return performanceData; }
	const HardwareMetrics& GetHardwareMetrics() const { return hardwareMetrics; }

	void SetTargetFrameRate(int fps) { targetFrameRate = fps; }
	int GetTargetFrameRate() const { return targetFrameRate; }

	// Time Management (2 cronómetros: Editor y Juego)
	SimulationState GetSimulationState() const { return gameClock.GetState(); }
	bool IsPlaying() const { return gameClock.GetState() == SimulationState::Playing; }
	bool IsPaused() const { return gameClock.GetState() == SimulationState::Paused; }
	bool IsStopped() const { return gameClock.GetState() == SimulationState::Stopped; }

	void Play();
	void Pause();
	void Step();
	void Stop();

	float GetEditorTimeSec() const { return startupTime.ReadSecFloat(); }
	float GetEditorTimeMSec() const { return startupTime.ReadMSec(); }
	float GetGameTimeSec() const { return gameClock.GetTimeSec(); }
	float GetGameTimerRawSec() const { return gameClock.GetRealTimeSec(); }
	float GetGameDt() const { return gameClock.GetDtMs(); }
	float GetTimeScale() const { return gameClock.GetTimeScale(); }
	void SetTimeScale(float scale) { gameClock.SetTimeScale(scale); }
	int GetGameFrameCount() const { return gameClock.GetFrameCount(); }

private:

	// Singleton: solo GetInstance lo crea y no se copia
	Engine();
	Engine(const Engine&) = delete;
	Engine& operator=(const Engine&) = delete;

	// Inicio y final de cada frame: tiempos, límite de FPS y métricas
	void PrepareUpdate();
	void FinishUpdate();

	// Llaman a la fase correspondiente de cada módulo
	bool PreUpdate();
	bool DoUpdate();
	bool PostUpdate();

	std::list<std::shared_ptr<Module>> moduleList;

public:

	enum EngineState
	{
		CREATE = 1,
		AWAKE,
		START,
		LOOP,
		CLEAN,
		FAIL,
		EXIT
	};

	// Módulos
	std::shared_ptr<Window> window;
	std::shared_ptr<Input> input;
	std::shared_ptr<Render> render;
	std::shared_ptr<Audio> audio;
	std::shared_ptr<TextureManager> textures;
	// Antes que 'scene': se destruye después, cuando la escena ya ha soltado sus recursos
	std::shared_ptr<ResourceManager> resources;
	std::shared_ptr<Scene> scene;
	std::shared_ptr<ModuleUI> ui;

private:

	// ms del último frame
	float dt;

	Timer startupTime;
	PerfTimer frameTime;
	PerfTimer lastSecFrameTime;

	GameClock gameClock; // estado del Play y reloj de juego

	int frameCount = 0;
	int lastSecFrameCount = 0;

	float averageFps = 0.0f;
	int secondsSinceStartup = 0;

	// Límite de FPS (0 = sin límite)
	int targetFrameRate = 60;

	PerformanceData performanceData;
	HardwareMetrics hardwareMetrics;
	void QueryHardwareMetrics();
	void UpdateMemoryMetrics();
};