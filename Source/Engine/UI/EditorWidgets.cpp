#include "EditorWidgets.h"

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>

namespace EditorWidgets
{
	void WrapMouseWhileDragging()
	{
		if (!ImGui::IsItemActive() || !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) return;

		// Los Drag de ImGui solo usan el eje X del ratón; los bordes son los de la ventana del sistema donde está el widget
		ImGuiIO& io = ImGui::GetIO();
		const ImGuiViewport* viewport = ImGui::GetWindowViewport();
		const float left = viewport->Pos.x, right = viewport->Pos.x + viewport->Size.x;
		const float margin = 2.0f;
		float targetX = io.MousePos.x;
		if (io.MousePos.x <= left + margin) targetX = right - 4.0f * margin;
		else if (io.MousePos.x >= right - margin) targetX = left + 4.0f * margin;
		else return;

		// ImGui ya cuenta el cursor en el sitio nuevo: así el MouseDelta del siguiente frame no incluye el salto y el valor
		// no cambia de golpe (EndFrame copia MousePos en MousePosPrev, por eso se mueven los dos)
		const ImVec2 target(targetX, io.MousePos.y);
		WarpMouse(viewport, target);
		io.MousePos = io.MousePosPrev = target;
	}

	void WarpMouse(const ImGuiViewport* viewport, const ImVec2& position)
	{
		// Relativo a la ventana y no SDL_WarpMouseGlobal: con escalado de pantalla y varios monitores las coordenadas
		// globales de SDL no coinciden con las de ImGui. El backend de SDL3 guarda en PlatformHandle el SDL_WindowID
		if (!viewport) return;
		SDL_Window* window = SDL_GetWindowFromID((SDL_WindowID)(intptr_t)viewport->PlatformHandle);
		if (!window) return;
		SDL_WarpMouseInWindow(window, position.x - viewport->Pos.x, position.y - viewport->Pos.y);
	}
}
