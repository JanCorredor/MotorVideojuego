#pragma once

#include <imgui.h>

// Logo del motor dibujado con primitivas de ImGui (sin imágenes): cubo isométrico con un anillo que gira
namespace BrandLogo
{
	// center: centro en pantalla; size: lado del cuadrado (px); time: segundos (0 = quieto); alpha: opacidad
	void Draw(ImDrawList* drawList, const ImVec2& center, float size, float time = 0.0f, float alpha = 1.0f);

	// Reserva un hueco de size x size en la ventana actual y dibuja el logo dentro
	void Widget(float size, float time = 0.0f, float alpha = 1.0f);

	// "MARUJA ENGINE" con el estilo de la marca desde 'topLeft'. Devuelve el tamaño ocupado
	ImVec2 DrawWordmark(ImDrawList* drawList, const ImVec2& topLeft, float titleSize, float alpha = 1.0f);
}
