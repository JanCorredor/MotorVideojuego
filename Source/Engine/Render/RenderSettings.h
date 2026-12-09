#pragma once

#include <glm/glm.hpp>

// Modo de visualización de normales (solo depuración, lo dibuja Render)
enum class NormalsMode
{
	None = 0,
	Vertex,  // una línea por vértice
	Face,    // una línea por triángulo (desde su centroide)
	Both
};

// Modo de dibujo de la vista Scene (la vista Game siempre es sólida)
enum class ShadingMode
{
	Shaded = 0,
	Wireframe,
	ShadedWireframe // aristas encima del sombreado
};

// Única fuente de verdad de las opciones de render. El Editor las edita a través de
// Render::SetSettings(); nadie más guarda copias persistentes de estos valores.
struct RenderSettings
{
	bool depthTest = true;
	bool cullFace = true;
	bool lighting = true;
	ShadingMode shading = ShadingMode::Shaded;
	bool vsync = true;

	bool showDepthBuffer = false;

	NormalsMode normals = NormalsMode::None;
	bool normalsAllObjects = false;   // false: solo el GameObject seleccionado
	bool highlightSelection = true;   // contorno del GameObject seleccionado
	glm::vec3 outlineColor = glm::vec3(1.0f, 0.6f, 0.1f);

	// Rejilla de referencia en el plano XZ y eje de coordenadas en el origen
	bool showGrid = true;
	bool showAxis = true;
	float gridCellSize = 1.0f;  // lado de la celda pequeña (cerca del suelo)
	float gridFadeScale = 1.0f; // multiplica la distancia a la que se desvanece

	// Frustum Culling de la vista Scene (el de Game lo decide cada cámara; el Octree se activa en Scene)
	bool editorFrustumCulling = true;
	bool cullingPreview = false; // la vista Scene descarta lo mismo que la Main Camera

	// Gizmos de depuración de la vista Scene
	bool drawAABB = false;         // AABB de las mallas: verde si la ve la Main Camera, rojo si no
	bool drawSelectedAABB = false; // caja de la selección con sus hijos (amarillo)
	bool drawOctree = false;
	bool drawFrustum = false;      // frustum de la Main Camera (ámbar) y de las cámaras seleccionadas
	bool drawPickRay = false;      // último rayo del picking (magenta)
};
