#pragma once

// Tema del editor: el oscuro de Unity, con un tinte mientras la escena está en Play
namespace EditorTheme
{
	// Geometría, colores y colores del gizmo 3D. Llamar tras ImGui::CreateContext()
	void ApplyUnityDark();

	// Tinte del modo Play: se puede llamar cada frame, solo actúa al cambiar
	void SetPlayModeTint(bool enabled);

	// Roboto con los iconos de Font Awesome fusionados, desde EditorResources/Fonts (junto al exe)
	void LoadFonts();
}
