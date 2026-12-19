#pragma once

#include "../Module.h"
#include "RenderSettings.h"
#include "../Scene/Octree.h"

#include "SDL3/SDL.h"
#include <glm/glm.hpp>
#include <array>
#include <vector>

class GameObject;

// Coste del culling del último frame en cada vista (se muestra en el editor)
struct RenderStats
{
	CullingStats scene;
	CullingStats game;
};

class Render : public Module
{
public:
	Render();
	virtual ~Render();

	bool Awake() override;
	bool Start() override;
	bool PreUpdate() override;
	bool Update(float dt) override;
	bool PostUpdate() override;
	bool CleanUp() override;

	void SetBackgroundColor(SDL_Color color);
	SDL_Color GetBackgroundColor() const { return background; }

	// Render settings (única fuente de verdad)
	const RenderSettings& GetSettings() const { return settings; }
	void SetSettings(const RenderSettings& newSettings);

	void SetVSync(bool enabled);
	bool GetVSync() const { return settings.vsync; }

	// Control en tiempo real de Grid y Axis
	bool IsGridEnabled() const { return settings.showGrid; }
	void SetGridEnabled(bool enabled) { settings.showGrid = enabled; }


	// Framebuffer de la escena
	unsigned int GetFramebufferID() const { return framebuffer; }
	unsigned int GetSceneTexture() const { return textureColorbuffer; }
	unsigned int GetRboID() const { return rbo; }
	bool IsFramebufferComplete() const { return fboComplete; }

	void SetViewportSize(int width, int height);
	int GetViewportWidth() const { return viewportWidth; }
	int GetViewportHeight() const { return viewportHeight; }

	// El Editor indica si el viewport de la escena es visible. Si no lo es, no se renderiza el pase 3D.
	void SetViewportVisible(bool visible) { viewportVisible = visible; }
	bool IsViewportVisible() const { return viewportVisible; }

	// Framebuffer de la vista Game
	unsigned int GetGameTexture() const { return gameTextureColorbuffer; }
	void SetGameViewportSize(int width, int height);
	int GetGameViewportWidth() const { return gameViewportWidth; }
	int GetGameViewportHeight() const { return gameViewportHeight; }
	void SetGameViewportVisible(bool visible) { gameViewportVisible = visible; }
	bool IsGameViewportVisible() const { return gameViewportVisible; }
	// Display que muestra la vista Game (0 = Display 1): se dibuja la cámara que apunta a él
	void SetGameDisplay(int display) { gameDisplay = display; }
	int GetGameDisplay() const { return gameDisplay; }

	//Z Buffer
	unsigned int GetDepthTexture() const { return linearDepthTexture; }

	const RenderStats& GetStats() const { return stats; }

private:
	struct RenderItem
	{
		GameObject* go = nullptr;
		glm::mat4 modelMatrix = glm::mat4(1.0f);
		float distanceSq = 0.0f; // a la cámara; solo para ordenar los transparentes
	};

	// Listas de dibujo reutilizadas entre frames (sin reservas por frame)
	std::vector<GameObject*> visibleObjects;
	std::vector<RenderItem> opaqueItems;
	std::vector<RenderItem> transparentItems;

	RenderSettings settings;
	RenderStats stats;
	SDL_Color background;
	bool viewportVisible = true;

	// Evita reallocations constantes reservando espacio previo
	static constexpr size_t INITIAL_DEBUG_BUFFER_CAPACITY = 10000;

	// Guardar último tamaño procesado para evitar recreate continuo
	int lastRequestedWidth = 0;
	int lastRequestedHeight = 0;

	// Framebuffer de la escena
	unsigned int framebuffer = 0;
	unsigned int textureColorbuffer = 0;
	unsigned int rbo = 0;
	bool fboComplete = false;
	int fboWidth = 0;
	int fboHeight = 0;
	int viewportWidth = 800;
	int viewportHeight = 600;
	void CreateFramebuffer(int width, int height);
	void DestroyFramebuffer();

	// Framebuffer de la vista Game
	bool gameViewportVisible = true;
	int gameDisplay = 0;
	unsigned int gameFramebuffer = 0;
	unsigned int gameTextureColorbuffer = 0;
	unsigned int gameDepthTextureBuffer = 0;
	bool gameFboComplete = false;
	int gameFboWidth = 0;
	int gameFboHeight = 0;
	int gameViewportWidth = 800;
	int gameViewportHeight = 600;
	void CreateGameFramebuffer(int width, int height);
	void DestroyGameFramebuffer();


	// Shaders
	unsigned int shaderProgram = 0;
	unsigned int lineShaderProgram = 0;
	unsigned int singleColorShaderProgram = 0; // Shader para el outline

	//ZBuffer
	unsigned int depthTextureBuffer = 0; // textura del Z-Buffer

	unsigned int depthDebugProgram = 0;
	unsigned int depthDebugVAO = 0, depthDebugVBO = 0;
	unsigned int linearDepthTexture = 0;

	struct DepthDebugUniforms
	{
		int nearPlane = -1, farPlane = -1, depthMap = -1;
	} du;

	struct SceneUniforms
	{
		int model = -1, view = -1, projection = -1;
		int color = -1, useTexture = -1, texture = -1, lighting = -1;
	} u;

	struct LineUniforms
	{
		int model = -1, view = -1, projection = -1, color = -1;
	} lu;

	struct SingleColorUniforms
	{
		int model = -1, view = -1, projection = -1, color = -1;
		int outlineWidth = -1;
	} scu;

	// Rejilla infinita por shader (sobre el cuadrado de depthDebugVAO) y ejes centrales en un buffer estático
	unsigned int gridProgram = 0;
	struct GridUniforms
	{
		int invViewProjection = -1, viewProjection = -1, planeAxis = -1;
		int fadeOrigin = -1, fadeDistance = -1, lodHeight = -1, cellSize = -1;
	} gu;

	void CreateGridResources();
	void DestroyGridResources();
	void DrawInfiniteGrid(const glm::mat4& view, const glm::mat4& projection);

	// Gizmos de la vista Scene: líneas con color por vértice en un solo buffer y una sola llamada de dibujo
	struct GizmoVertex
	{
		glm::vec3 position;
		glm::vec3 color;
	};
	unsigned int gizmoProgram = 0;
	int gizmoViewProjection = -1;
	unsigned int gizmoVAO = 0;
	unsigned int gizmoVBO = 0;
	size_t gizmoVBOCapacityBytes = 0;
	std::vector<GizmoVertex> gizmoLines;   // reutilizados entre frames
	std::vector<AABB> gizmoBoxes;
	std::vector<GameObject*> gizmoObjects;

	void AddGizmoLine(const glm::vec3& a, const glm::vec3& b, const glm::vec3& color);
	void AddGizmoBox(const std::array<glm::vec3, 8>& corners, const glm::vec3& color);
	void DrawSceneGizmos(const glm::mat4& viewProjection, const std::vector<GameObject*>& topLevelSelection);
	void FlushGizmoLines(const glm::mat4& viewProjection);
	float GetGameAspectRatio() const; // el de la vista Game (o el de Scene si aún no tiene tamaño)

	// Dibujo de depuración (normales + contorno de selección): un único VAO/VBO persistente
	unsigned int debugVAO = 0;
	unsigned int debugVBO = 0;
	size_t debugVBOCapacityBytes = 0;
	std::vector<float> debugVertexLines; // reutilizado entre frames (sin realloc)
	std::vector<float> debugFaceLines;

	// Pilas de los recorridos de normales y contorno, reutilizadas entre frames (std::stack reservaba por nodo)
	struct NormalNode { GameObject* go; glm::mat4 parentMatrix; };
	struct OutlineNode { GameObject* go; bool activeGroup; };
	std::vector<NormalNode> normalStack;
	std::vector<OutlineNode> outlineStack;

	void RenderScene();
	void RenderGame();
	void BindDefaultFramebuffer();

	// Rellena visibleObjects (con o sin frustum culling) y devuelve el coste de la consulta
	CullingStats CollectVisibleObjects(const glm::mat4& cullViewProj, bool frustumCulling);
	// Opacos primero y después los transparentes, de lejos a cerca
	void DrawObjects(const std::vector<GameObject*>& objects, const glm::vec3& cameraPosition);

	void DrawSingleGameObject(GameObject* go, const glm::mat4& parentMatrix);
	void DrawDebug(const glm::mat4& view, const glm::mat4& projection, const std::vector<GameObject*>& topLevelSelection);
	void DrawShadedWireframe(const std::vector<GameObject*>& objects, const glm::mat4& view, const glm::mat4& projection);
	void CollectNormals(GameObject* go, const glm::mat4& parentMatrix);
	void AppendNormals(GameObject* go, const glm::mat4& worldMatrix);
	void DrawSelectionOutline(const std::vector<GameObject*>& roots, const GameObject* active, const glm::mat4& view, const glm::mat4& projection);
};
