#include "Engine.h"
#include "Window/Window.h"
#include "Input/Input.h"
#include "Render/Render.h"
#include "Audio/Audio.h"
#include "Render/Texture/TextureManager.h"
#include "ResourceManagement/ResourceManager.h"
#include "Scene/Scene.h"
#include "UI/ModuleUI.h"
#include "System/SystemInfo.h"
#include "FileSystem/FileSystem.h"
#include "../Utils/Log.h"

#include <glad/glad.h>
#include <imgui.h>

#ifdef _DEBUG
#include <tracy/Tracy.hpp>
#endif

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

Engine::Engine()
{
    LOG("Constructor Engine::Engine");

    // Mide lo que tarda el constructor (se escribe en el log al final)
	Timer timer = Timer();
    startupTime = Timer();
    frameTime = PerfTimer();
    lastSecFrameTime = PerfTimer();


    // Módulos
    window = std::make_shared<Window>();
    input = std::make_shared<Input>();
    render = std::make_shared<Render>();
    audio = std::make_shared<Audio>();
    textures = std::make_shared<TextureManager>();
    resources = std::make_shared<ResourceManager>();
    scene = std::make_shared<Scene>();
    ui = std::make_shared<ModuleUI>();


    // Orden de Awake / Start / Update; CleanUp va al revés
    AddModule(std::static_pointer_cast<Module>(window));
    AddModule(std::static_pointer_cast<Module>(input));
    AddModule(std::static_pointer_cast<Module>(audio));
    AddModule(std::static_pointer_cast<Module>(textures));
    AddModule(std::static_pointer_cast<Module>(resources));
    AddModule(std::static_pointer_cast<Module>(scene));
    AddModule(std::static_pointer_cast<Module>(ui));

    // Render el último
    AddModule(std::static_pointer_cast<Module>(render));

	LOG("Timer App Constructor: %f", timer.ReadMSec());
}

// Singleton: se crea en la primera llamada y se destruye al salir
Engine& Engine::GetInstance() {
    static Engine instance;
    return instance;
}

void Engine::AddModule(std::shared_ptr<Module> module){
    module->Init();
    moduleList.push_back(module);
}

bool Engine::Awake() {

    Timer timer = Timer();

    LOG("Engine::Awake");

    // Antes que cualquier módulo: todas las rutas de proyecto dependen de la raíz que encuentra
    if (!FileSystem::Init())
    {
        LOG_ERROR("[Engine] No se pudieron crear las carpetas del proyecto");
    }

    bool result = true;
    for (const std::shared_ptr<Module>& module : moduleList)
    {
        LOG("[Engine] Inicializando módulo: %s (Awake)", module->name.c_str());
        result = module->Awake();

        if (!result) {
            LOG_ERROR("[Engine] Falló la inicialización (Awake) del módulo: %s", module->name.c_str());
            break;
        }
    }

    LOG("Timer App Awake(): %f ms", timer.ReadMSec());

    return result;

}

bool Engine::Start() {

    Timer timer = Timer();

    LOG("Engine::Start");

    bool result = true;
    for (const std::shared_ptr<Module>& module : moduleList) {
        LOG("[Engine] Arrancando módulo: %s (Start)", module->name.c_str());
        result = module->Start();
        if (!result) {
            LOG_ERROR("[Engine] Falló el arranque (Start) del módulo: %s", module->name.c_str());
            break;
        }
    }

    LOG("Timer App Start(): %f ms", timer.ReadMSec());

    QueryHardwareMetrics();
    UpdateMemoryMetrics();

    return result;
}

bool Engine::Update()
{
#ifdef _DEBUG
    ZoneScoped;
#endif
    bool ret = true;
    PrepareUpdate();

    if (input->GetWindowEvent(WE_QUIT) == true)
    {
        if (IsStopped() && scene && scene->IsSceneDirty() && ui && !ui->IsExitConfirmed())
        {
            input->ClearWindowEvent(WE_QUIT);
            ui->RequestExitWithGuard();
        }
        else
        {
            ret = false;
        }
    }

    if (ret == true)
        ret = PreUpdate();

    if (ret == true)
        ret = DoUpdate();

    if (ret == true)
        ret = PostUpdate();

    FinishUpdate();
#ifdef _DEBUG
    // Fin del frame (espera del límite de FPS incluida): Tracy mide los ms por frame entre marcas
    FrameMark;
#endif
    return ret;
}

bool Engine::CleanUp() {

    Timer timer = Timer();

    LOG("Engine::CleanUp");

    // En orden inverso al de Awake
    bool result = true;
    for (std::list<std::shared_ptr<Module>>::reverse_iterator it = moduleList.rbegin(); it != moduleList.rend(); ++it) {
        LOG("[Engine] Limpiando módulo: %s (CleanUp)", (*it)->name.c_str());
        if (!(*it)->CleanUp()) {
            LOG_ERROR("[Engine] Falló la limpieza (CleanUp) del módulo: %s", (*it)->name.c_str());
            result = false;
        }
    }

    LOG("Timer App CleanUp(): %f ms", timer.ReadMSec());

    return result;
}

// ---------------------------------------------
void Engine::PrepareUpdate()
{
#ifdef _DEBUG
    ZoneScoped;
#endif
    frameTime.Start();
}

// ---------------------------------------------
void Engine::FinishUpdate()
{
#ifdef _DEBUG
    ZoneScoped;
#endif
    // Limita los FPS a targetFrameRate
    double currentDt = frameTime.ReadMs();
	float maxFrameDuration = 1000.0f / targetFrameRate;
    if (targetFrameRate > 0 && currentDt < maxFrameDuration) {
        Uint32 delay = (Uint32)(maxFrameDuration - currentDt);
        SDL_Delay(delay);
    }

    frameCount++;

    // Segundos desde el arranque (resolución de ms basta)
    secondsSinceStartup = startupTime.ReadSec();

    // ms del frame, espera incluida
    dt = (float)frameTime.ReadMs();

    // Cronómetro del juego: como dt, lo usan los módulos en el frame siguiente
    gameClock.Advance(dt);

    lastSecFrameCount++;

    // Media de FPS: se mezcla con los frames del último segundo
    if (lastSecFrameTime.ReadMs() > 1000) {
        lastSecFrameTime.Start();
        averageFps = (averageFps + lastSecFrameCount) / 2;
        lastSecFrameCount = 0;
    }

    // Datos de rendimiento para Configuration
    performanceData.totalFrames = frameCount;
    performanceData.uptimeSeconds = (float)secondsSinceStartup;
    performanceData.currentMs = dt;
    performanceData.currentFps = (dt > 0.0f) ? (1000.0f / dt) : 0.0f;

    performanceData.fpsHistory[performanceData.historyIndex] = performanceData.currentFps;
    performanceData.msHistory[performanceData.historyIndex] = performanceData.currentMs;
    performanceData.historyIndex = (performanceData.historyIndex + 1) % PerformanceData::HISTORY_CAPACITY;

    // Mínimo y máximo sin los primeros frames de calentamiento
    if (frameCount > 10)
    {
        if (performanceData.minFps == 0.0f || (performanceData.currentFps > 0.0f && performanceData.currentFps < performanceData.minFps))
            performanceData.minFps = performanceData.currentFps;
        if (performanceData.currentFps > performanceData.maxFps)
            performanceData.maxFps = performanceData.currentFps;

        if (performanceData.minMs == 0.0f || (performanceData.currentMs > 0.0f && performanceData.currentMs < performanceData.minMs))
            performanceData.minMs = performanceData.currentMs;
        if (performanceData.currentMs > performanceData.maxMs)
            performanceData.maxMs = performanceData.currentMs;
    }
    performanceData.avgFps = averageFps;
    performanceData.avgMs = (averageFps > 0.0f) ? (1000.0f / averageFps) : 0.0f;

    // Consultar la memoria al sistema cuesta: cada 60 frames
    if (frameCount % 60 == 0)
    {
        UpdateMemoryMetrics();
    }
}


bool Engine::PreUpdate()
{
#ifdef _DEBUG
    ZoneScoped;
#endif
    bool result = true;
    for (const std::shared_ptr<Module>& module : moduleList) {
        result = module->PreUpdate();
        if (!result) {
            break;
        }
    }

    return result;
}

bool Engine::DoUpdate()
{
#ifdef _DEBUG
    ZoneScoped;
#endif
    bool result = true;
    for (const std::shared_ptr<Module>& module : moduleList) {
        result = module->Update(dt);
        if (!result) {
            break;
        }
    }

    return result;
}

bool Engine::PostUpdate()
{
#ifdef _DEBUG
    ZoneScoped;
#endif
    bool result = true;
    for (const std::shared_ptr<Module>& module : moduleList) {
        result = module->PostUpdate();
        if (!result) {
            break;
        }
    }

    return result;
}

void Engine::QueryHardwareMetrics()
{
	SystemInfo sys = SystemInfo::Query();

	hardwareMetrics.cpuCores = sys.cpuCores;
	hardwareMetrics.systemRamMB = sys.systemRamMB;
	hardwareMetrics.cpuCacheLineSize = sys.cpuCacheLineSize;
	hardwareMetrics.hasAVX = sys.hasAVX;
	hardwareMetrics.hasAVX2 = sys.hasAVX2;
	hardwareMetrics.hasAVX512 = sys.hasAVX512;
	hardwareMetrics.hasSSE = sys.hasSSE;
	hardwareMetrics.hasSSE2 = sys.hasSSE2;
	hardwareMetrics.hasSSE3 = sys.hasSSE3;
	hardwareMetrics.hasSSE41 = sys.hasSSE41;
	hardwareMetrics.hasSSE42 = sys.hasSSE42;

	hardwareMetrics.gpuVendor = sys.gpuVendor;
	hardwareMetrics.gpuRenderer = sys.gpuRenderer;
	hardwareMetrics.gpuVersion = sys.glVersion;
	hardwareMetrics.glslVersion = sys.glslVersion;
	hardwareMetrics.maxTextureSize = sys.maxTextureSize;
	hardwareMetrics.maxViewportDims[0] = sys.maxViewportDims[0];
	hardwareMetrics.maxViewportDims[1] = sys.maxViewportDims[1];

	hardwareMetrics.osPlatform = sys.osPlatform;
	hardwareMetrics.sdlVersion = sys.sdlVersion;
	hardwareMetrics.openglVersion = sys.glVersion;
	hardwareMetrics.devilVersion = sys.devilVersion;
	hardwareMetrics.assimpVersion = sys.assimpVersion;
	hardwareMetrics.imguiVersion = IMGUI_VERSION;
}

void Engine::UpdateMemoryMetrics()
{
#ifdef _WIN32
	PROCESS_MEMORY_COUNTERS_EX pmc;
	if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc)))
	{
		performanceData.processMemoryMB = (size_t)(pmc.WorkingSetSize / (1024 * 1024));
		performanceData.processPeakMemoryMB = (size_t)(pmc.PeakWorkingSetSize / (1024 * 1024));
		performanceData.processPrivateMemoryMB = (size_t)(pmc.PrivateUsage / (1024 * 1024));
	}
#endif

	// VRAM dedicada (extensión NVX de NVIDIA o ATI de AMD)
	GLint totalMemKb = 0;
	GLint curAvailMemKb = 0;
	if (glGetString != nullptr && glGetString(GL_VERSION) != nullptr)
	{
		// GL_GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX 0x9048
		glGetIntegerv(0x9048, &totalMemKb);
		// GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX 0x9049
		glGetIntegerv(0x9049, &curAvailMemKb);
		// Limpiar posible GL_INVALID_ENUM en GPUs Intel/AMD sin extensión NVX
		while (glGetError() != GL_NO_ERROR) {}

		if (totalMemKb > 0)
		{
			hardwareMetrics.vramTotalMB = totalMemKb / 1024;
			hardwareMetrics.vramAvailableMB = curAvailMemKb / 1024;
		}
		else
		{
			// Extensión ATI de AMD: GL_VBO_FREE_MEMORY_ATI 0x87FB
			GLint atiMem[4] = { 0 };
			glGetIntegerv(0x87FB, atiMem);
			while (glGetError() != GL_NO_ERROR) {}
			if (atiMem[0] > 0)
			{
				hardwareMetrics.vramAvailableMB = atiMem[0] / 1024;
				if (hardwareMetrics.vramTotalMB == 0)
					hardwareMetrics.vramTotalMB = hardwareMetrics.vramAvailableMB;
			}
		}
	}
}

void Engine::Play()
{
	if (IsStopped())
	{
		// Con un cambio de escena pendiente se guardaría la escena que está a punto de sustituirse
		if (scene && scene->HasPendingSceneChange())
		{
			LOG_WARNING("[TimeManagement] Play ignorado: hay un cambio de escena pendiente para el siguiente frame.");
			return;
		}
		// Sin copia, Stop no podría devolver la escena a como estaba
		if (scene && !scene->SavePlaySnapshot())
		{
			LOG_ERROR("[TimeManagement] Play cancelado: no se pudo copiar la escena.");
			return;
		}
		gameClock.Play();
		LOG("[TimeManagement] Modo PLAY iniciado. Cronómetro de juego en marcha.");
	}
	else if (IsPaused())
	{
		gameClock.Play();
		LOG("[TimeManagement] Simulación reanudada (Resume).");
	}
}

void Engine::Pause()
{
	// Con la escena parada empieza el Play ya en pausa, para avanzar con Step desde el primer frame
	if (IsStopped())
	{
		Play();
	}
	if (IsPlaying())
	{
		gameClock.Pause();
		LOG("[TimeManagement] Simulación en PAUSA (Tiempo de juego: %.2f s).", gameClock.GetTimeSec());
	}
}

void Engine::Step()
{
	if (IsPaused())
	{
		gameClock.Step();
		LOG("[TimeManagement] Avanzando 1 frame en modo Pausa (Step).");
	}
}

void Engine::Stop()
{
	if (!IsStopped())
	{
		gameClock.Stop();

		if (scene)
		{
			// Se restaura al principio del siguiente frame, no a mitad del actual
			scene->RequestRestorePlaySnapshot();
		}
		LOG("[TimeManagement] Modo STOP: cronómetro de juego reiniciado y escena restaurada al estado inicial.");
	}
}


