#pragma once

#include "EditorIcons.h"
#include "../Scene/GameObjects/Components/Component.h"

#include <imgui.h>

// Ayudantes de dibujo que comparten varias ventanas del editor
namespace EditorWidgets
{
	// Tooltip del último widget, también si está desactivado
	inline void IconTooltip(const char* text)
	{
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("%s", text);
		}
	}

	// Botón con sus propios colores (normal / hover / pulsado)
	inline bool ColoredButton(const char* label, const ImVec2& size, const ImVec4& color, const ImVec4& hovered, const ImVec4& active)
	{
		ImGui::PushStyleColor(ImGuiCol_Button, color);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hovered);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
		const bool pressed = ImGui::Button(label, size);
		ImGui::PopStyleColor(3);
		return pressed;
	}

	// Botón que se queda hundido y azulado mientras está activo
	inline bool ToggleButton(const char* label, bool active, const ImVec2& size = ImVec2(0.0f, 0.0f))
	{
		if (!active) return ImGui::Button(label, size);
		return ColoredButton(label, size, EditorPalette::TOGGLE_ON, EditorPalette::ACCENT_HOVERED, EditorPalette::ACCENT_ACTIVE);
	}

	// Botón plano: sin fondo hasta que se pasa el ratón (iconos de las barras)
	inline bool FlatButton(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f), bool active = false)
	{
		ImGui::PushStyleColor(ImGuiCol_Button, active ? EditorPalette::TOGGLE_ON : ImVec4(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? EditorPalette::ACCENT_HOVERED : ImVec4(1, 1, 1, 0.10f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, active ? EditorPalette::ACCENT_ACTIVE : ImVec4(1, 1, 1, 0.18f));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
		const bool pressed = ImGui::Button(label, size);
		ImGui::PopStyleVar();
		ImGui::PopStyleColor(3);
		return pressed;
	}

	// Llamar justo después de un DragFloat/DragInt: mientras se arrastra, el cursor da la vuelta por los bordes de la
	// ventana (como en Unity) y el valor sigue cambiando sin tope
	void WrapMouseWhileDragging();

	// Mueve el cursor del sistema a una posición de ImGui (coordenadas del escritorio de ImGui) dentro de ese viewport
	void WarpMouse(const ImGuiViewport* viewport, const ImVec2& position);

	inline const char* GetComponentTypeName(ComponentType type)
	{
		switch (type)
		{
		case COMPONENT_TRANSFORM: return "Transform";
		case COMPONENT_MESH:      return "Mesh";
		case COMPONENT_MATERIAL:  return "Texture & Material";
		case COMPONENT_CAMERA:    return "Camera";
		default:                  return "Component";
		}
	}
}
