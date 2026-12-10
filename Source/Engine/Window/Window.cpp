#include "Window.h"
#include "../../Utils/Log.h"
#include <glad/glad.h>

Window::Window() : Module()
{
	window = NULL;
	glContext = nullptr;
	name = "window";
}

Window::~Window()
{
}

bool Window::Awake()
{
	LOG("[SDL3] Inicializando subsistema de video...");
	
	// Icono de la ventana y la barra de tareas: el recurso 1 del ejecutable, el mismo .ico generado desde BrandLogo
	SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
	SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");

	if (SDL_Init(SDL_INIT_VIDEO) != true)
	{
		LOG_ERROR("[SDL3] No se pudo inicializar SDL_VIDEO: %s", SDL_GetError());
		return false;
	}

	int sdlVersion = SDL_GetVersion();
	LOG("[SDL3] Inicializado correctamente (Versión SDL: %d.%d.%d)",
		SDL_VERSIONNUM_MAJOR(sdlVersion), SDL_VERSIONNUM_MINOR(sdlVersion), SDL_VERSIONNUM_MICRO(sdlVersion));

	// Contexto OpenGL 4.6 Core con doble búfer, profundidad de 24 bits y stencil de 8
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
	SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

	SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
	SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);

	Uint32 flags = SDL_WINDOW_OPENGL;

#ifdef WINDOW_FULLSCREEN
	flags |= SDL_WINDOW_FULLSCREEN;
#endif

	flags |= SDL_WINDOW_RESIZABLE;

	lastAppliedWindowTitle = title + sceneTitleSuffix;
	window = SDL_CreateWindow(lastAppliedWindowTitle.c_str(), windowWidth, windowHeight, flags);

	if (window == NULL)
	{
		LOG_ERROR("[SDL3] Error al crear ventana (%dx%d): %s", windowWidth, windowHeight, SDL_GetError());
		return false;
	}

	LOG("[SDL3] Ventana creada con éxito (%dx%d, flags: 0x%X)", windowWidth, windowHeight, flags);

	SDL_SetWindowMinimumSize(window, MIN_WIDTH, MIN_HEIGHT);
	SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	SDL_ShowWindow(window);
	SDL_RaiseWindow(window);
	RefreshSize();

	glContext = SDL_GL_CreateContext(window);

	if (glContext == nullptr)
	{
		LOG_ERROR("[OpenGL] Error al crear contexto OpenGL: %s", SDL_GetError());

		SDL_DestroyWindow(window);
		window = nullptr;
		SDL_Quit();

		return false;
	}

	LOG("[OpenGL] Contexto OpenGL 4.6 Core Profile creado exitosamente.");
	SDL_GL_SetSwapInterval(1);

	// GLAD carga los punteros a las funciones de OpenGL
	LOG("[GLAD] Cargando punteros de funciones OpenGL...");
	if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress)))
	{
		LOG_ERROR("[GLAD] Fallo crítico al inicializar punteros GLAD con SDL_GL_GetProcAddress");

		SDL_GL_DestroyContext(glContext);
		glContext = nullptr;
		SDL_DestroyWindow(window);
		window = nullptr;
		SDL_Quit();

		return false;
	}

	LOG("[OpenGL] Driver detectado: %s", glGetString(GL_RENDERER));
	LOG("[OpenGL] Fabricante: %s", glGetString(GL_VENDOR));
	LOG("[OpenGL] Versión de OpenGL: %s", glGetString(GL_VERSION));
	LOG("[OpenGL] Versión de Shading Language (GLSL): %s", glGetString(GL_SHADING_LANGUAGE_VERSION));

	return true;
}

bool Window::CleanUp()
{
	LOG("Destroying SDL window and quitting all SDL systems");

	if (glContext != nullptr)
	{
		SDL_GL_DestroyContext(glContext);
		glContext = nullptr;
	}


	if (window != nullptr)
	{
		SDL_DestroyWindow(window);
		window = nullptr;
	}

	SDL_Quit();
	return true;
}

void Window::SetTitle(const std::string& newTitle)
{
	title = newTitle;
	std::string fullTitle = title + sceneTitleSuffix;
	if (window != nullptr && fullTitle != lastAppliedWindowTitle)
	{
		lastAppliedWindowTitle = fullTitle;
		SDL_SetWindowTitle(window, lastAppliedWindowTitle.c_str());
	}
}

void Window::SetSceneTitleInfo(const std::string& suffix)
{
	sceneTitleSuffix = suffix;
	std::string fullTitle = title + sceneTitleSuffix;
	if (window != nullptr && fullTitle != lastAppliedWindowTitle)
	{
		lastAppliedWindowTitle = fullTitle;
		SDL_SetWindowTitle(window, lastAppliedWindowTitle.c_str());
	}
}

void Window::SetSize(int width, int height)
{
	if (window == nullptr) return;

	// SDL_SetWindowSize solo afecta al tamaño en modo ventana
	if (HasFlag(SDL_WINDOW_FULLSCREEN) || HasFlag(SDL_WINDOW_MAXIMIZED)) return;

	width = SDL_max(width, MIN_WIDTH);
	height = SDL_max(height, MIN_HEIGHT);
	if (width == windowWidth && height == windowHeight) return;

	if (SDL_SetWindowSize(window, width, height))
	{
		// Se refleja de inmediato en el Editor; si el SO ajusta el tamaño final,
		// el evento SDL_EVENT_WINDOW_RESIZED lo corregirá a través de RefreshSize()
		windowWidth = width;
		windowHeight = height;
	}
	else
	{
		LOG_WARNING("[SDL3] No se pudo cambiar el tamaño de la ventana a %dx%d: %s", width, height, SDL_GetError());
	}
}

void Window::RefreshSize()
{
	if (window == nullptr) return;

	int w = 0, h = 0;
	if (SDL_GetWindowSize(window, &w, &h) && w > 0 && h > 0)
	{
		windowWidth = w;
		windowHeight = h;
	}
}

int Window::GetScale() const
{
	return windowScale;
}

bool Window::HasFlag(SDL_WindowFlags flag) const
{
	return window != nullptr && (SDL_GetWindowFlags(window) & flag) != 0;
}

void Window::SetResizable(bool resizable)
{
	if (window == nullptr) return;

	SDL_SetWindowResizable(window, resizable);
	SDL_SyncWindow(window);
	RefreshSize();
}

bool Window::IsResizable() const
{
	return HasFlag(SDL_WINDOW_RESIZABLE);
}

void Window::SetBorderless(bool borderless)
{
	if (window == nullptr) return;

	SDL_SetWindowBordered(window, !borderless);
	SDL_SyncWindow(window);
	RefreshSize();
}

bool Window::IsBorderless() const
{
	return HasFlag(SDL_WINDOW_BORDERLESS);
}

bool Window::IsFullscreen() const
{
	return HasFlag(SDL_WINDOW_FULLSCREEN);
}

void Window::SetFullscreen(bool enabled)
{
	if (window == nullptr) return;

	// Posición relativa del ratón, para dejarlo en el mismo sitio tras el cambio
	float mouseX, mouseY;
	SDL_GetMouseState(&mouseX, &mouseY);

	const float relX = (windowWidth > 0) ? mouseX / (float)windowWidth : 0.5f;
	const float relY = (windowHeight > 0) ? mouseY / (float)windowHeight : 0.5f;

	SDL_SetWindowFullscreen(window, enabled);
	SDL_SetWindowMouseGrab(window, enabled);
	SDL_SyncWindow(window);

	// Tamaño real tras el cambio de modo
	RefreshSize();

	SDL_WarpMouseInWindow(window, relX * windowWidth, relY * windowHeight);
}
