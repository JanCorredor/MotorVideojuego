#pragma once

#include "../Module.h"
#include <SDL3/SDL.h>
#include <glm/vec2.hpp> // Incluir solo vec2.hpp en lugar de <glm/glm.hpp> acelera la compilación
#include <string>

#define MAX_KEYS 300
#define NUM_MOUSE_BUTTONS 5

enum EventWindow
{
	WE_QUIT = 0,
	WE_HIDE = 1,
	WE_SHOW = 2,
	WE_COUNT
};

enum KeyState
{
	KEY_IDLE = 0,
	KEY_DOWN,
	KEY_REPEAT,
	KEY_UP
};

enum GamepadButton
{
	GAMEPAD_A = 0,
	GAMEPAD_B = 1,
	GAMEPAD_X = 2,
	GAMEPAD_Y = 3,
	GAMEPAD_LB = 4,
	GAMEPAD_RB = 5,
	GAMEPAD_BACK = 6,
	GAMEPAD_START = 7,
	GAMEPAD_LSTICK = 8,
	GAMEPAD_RSTICK = 9,
	GAMEPAD_GUIDE = 10,
	GAMEPAD_COUNT = 11
};

enum GamepadAxis
{
	GAMEPAD_AXIS_LSTICK_X = 0,
	GAMEPAD_AXIS_LSTICK_Y = 1,
	GAMEPAD_AXIS_RSTICK_X = 2,
	GAMEPAD_AXIS_RSTICK_Y = 3,
	GAMEPAD_AXIS_LT = 4,
	GAMEPAD_AXIS_RT = 5,
	GAMEPAD_AXIS_COUNT = 6
};

class Input : public Module
{
public:
	Input();
	virtual ~Input();

	// Ciclo de vida
	bool Awake();
	bool Start();
	bool PreUpdate();
	bool CleanUp();

	// Teclado
	KeyState GetKey(int id) const;
	bool GetKeyDown(int id) const;
	// Pulsada este frame o mantenida
	bool IsKeyHeld(int id) const { const KeyState s = GetKey(id); return s == KEY_DOWN || s == KEY_REPEAT; }
	// Modificadores: cualquiera de los dos lados
	bool IsCtrl() const { return IsKeyHeld(SDL_SCANCODE_LCTRL) || IsKeyHeld(SDL_SCANCODE_RCTRL); }
	bool IsShift() const { return IsKeyHeld(SDL_SCANCODE_LSHIFT) || IsKeyHeld(SDL_SCANCODE_RSHIFT); }
	bool IsAlt() const { return IsKeyHeld(SDL_SCANCODE_LALT) || IsKeyHeld(SDL_SCANCODE_RALT); }

	// Mando
	KeyState GetGamepadButton(GamepadButton button) const;
	float GetGamepadAxis(GamepadAxis axis) const;
	bool IsGamepadConnected() const { return gamepadConnected; }

	// Eventos de ventana
	bool GetWindowEvent(EventWindow ev);
	void ClearWindowEvent(EventWindow ev) { if (ev >= 0 && ev < WE_COUNT) windowEvents[ev] = false; }

	// Ratón
	KeyState GetMouseButton(int id) const;
	bool IsMouseHeld(int id) const { const KeyState s = GetMouseButton(id); return s == KEY_DOWN || s == KEY_REPEAT; }
	bool IsMouseDown(int id) const { return GetMouseButton(id) == KEY_DOWN; }
	glm::vec2 GetMouseDelta() const;
	float GetMouseScrollDelta() const;
	void ClearMouseInput();
	int GetMouseX() const { return mouseX; }
	int GetMouseY() const { return mouseY; }
	int GetMouseMotionX() const { return mouseMotionX; }
	int GetMouseMotionY() const { return mouseMotionY; }

	// Navegación de la UI con el mando
	void UpdateUINavigation();
	void SetNavigationEnabled(bool enabled) { navigationEnabled = enabled; }
	bool IsNavigationEnabled() const { return navigationEnabled; }

	// Ficheros soltados en la ventana
	bool HasDroppedFile() const { return fileDropped; }
    std::string GetDroppedFilePath() const { return droppedFilePath; }
    void ClearDroppedFile() { fileDropped = false; droppedFilePath.clear(); }

private:
	// Eventos de ventana
	bool windowEvents[WE_COUNT];

	// Teclado
	KeyState* keyboard;

	// Ratón
	KeyState mouseButtons[NUM_MOUSE_BUTTONS];
	int mouseMotionX;
	int mouseMotionY;
	int mouseX;
	int mouseY;
	float mouseScrollDelta;

	// Mando
	bool gamepadConnected;
	SDL_Gamepad* gamepad;
	KeyState gamepadButtons[GAMEPAD_COUNT];
	float gamepadAxes[GAMEPAD_AXIS_COUNT];

	// Navegación de la UI con el mando
	bool navigationEnabled;
	float stickThresholdX;
	float stickThresholdY;
	float lastStickX;
	float lastStickY;

	void UpdateGamepadState();
	void UpdateGamepadButtons();

	// Ficheros soltados en la ventana
	bool fileDropped = false;
    std::string droppedFilePath;
};