#include "Render.h"

//GLM Math Library
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "../Scene/GameObjects/GameObject.h"

//////////////////////////
#include "../Engine.h"
#include "../Window/Window.h"
#include "../../Utils/Log.h"
#include "../../Utils/OpenGLDebug.h"

#include <glad/glad.h>

#include "../Scene/Scene.h"
#include "../Scene/GameObjects/Components/TransformComponent.h"
#include "../Scene/GameObjects/Components/MeshComponent.h"
#include "../Scene/GameObjects/Components/MaterialComponent.h"
#include "../Scene/GameObjects/Components/CameraComponent.h"

#include "../Geometry/AABB.h"
#include "../Geometry/Frustum.h"
#include "../FileSystem/FileSystem.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stack>

#ifdef _DEBUG
#include <tracy/Tracy.hpp>
#endif


// -----------------------------------------------------------------------------
// Helper: compila y enlaza un programa de shaders registrando cualquier error.
// Devuelve 0 si algo falla: quien lo usa debe saltarse ese pase
// -----------------------------------------------------------------------------
static unsigned int BuildProgram(const char* vertexSource, const char* fragmentSource, const char* label,
	const std::string& vertexPath, const std::string& fragmentPath)
{
	char infoLog[512];
	int success = 0;
	bool ok = true;

	unsigned int vs = glCreateShader(GL_VERTEX_SHADER);
	glShaderSource(vs, 1, &vertexSource, NULL);
	glCompileShader(vs);
	glGetShaderiv(vs, GL_COMPILE_STATUS, &success);
	if (!success) {
		glGetShaderInfoLog(vs, 512, NULL, infoLog);
		LOG_ERROR("[OpenGL] Error compilando Vertex Shader (%s) '%s': %s", label, vertexPath.c_str(), infoLog);
		ok = false;
	} else {
		LOG("[OpenGL] Vertex Shader (%s) compilado con éxito", label);
	}

	unsigned int fs = glCreateShader(GL_FRAGMENT_SHADER);
	glShaderSource(fs, 1, &fragmentSource, NULL);
	glCompileShader(fs);
	glGetShaderiv(fs, GL_COMPILE_STATUS, &success);
	if (!success) {
		glGetShaderInfoLog(fs, 512, NULL, infoLog);
		LOG_ERROR("[OpenGL] Error compilando Fragment Shader (%s) '%s': %s", label, fragmentPath.c_str(), infoLog);
		ok = false;
	} else {
		LOG("[OpenGL] Fragment Shader (%s) compilado con éxito", label);
	}

	unsigned int program = 0;
	if (ok) {
		program = glCreateProgram();
		glAttachShader(program, vs);
		glAttachShader(program, fs);
		glLinkProgram(program);
		glGetProgramiv(program, GL_LINK_STATUS, &success);
		if (!success) {
			glGetProgramInfoLog(program, 512, NULL, infoLog);
			LOG_ERROR("[OpenGL] Error enlazando Shader Program (%s) '%s' + '%s': %s", label, vertexPath.c_str(), fragmentPath.c_str(), infoLog);
			glDeleteProgram(program);
			program = 0;
		} else {
			LOG("[OpenGL] Shader Program (%s) enlazado exitosamente (Program ID: %u)", label, program);
		}
	}

	glDeleteShader(vs);
	glDeleteShader(fs);
	return program;
}

// -1 sin consultar a GL si el programa no se cargó (glGetUniformLocation(0) da GL_INVALID_VALUE)
static int UniformLocation(unsigned int program, const char* name)
{
	return program != 0 ? glGetUniformLocation(program, name) : -1;
}

// Lee EditorResources/Shaders/<name>.vert y <name>.frag y los compila. 0 si falta un fichero o no compila
static unsigned int BuildProgramFromFiles(const char* name, const char* label)
{
	const std::string& resources = FileSystem::GetEngineResourcesDir();
	// Sin EditorResources/ el error muestra dónde debería estar (junto al exe)
	const std::string shadersDir = (resources.empty() ? FileSystem::GetExecutableDir() + FileSystem::ENGINE_RESOURCES_DIR : resources) + "/Shaders";
	const std::string vertexPath = shadersDir + "/" + name + ".vert";
	const std::string fragmentPath = shadersDir + "/" + name + ".frag";

	std::string vertexSource;
	std::string fragmentSource;
	bool ok = true;
	if (!FileSystem::ReadDiskText(vertexPath, vertexSource)) {
		LOG_ERROR("[OpenGL] No se pudo leer el Vertex Shader (%s): '%s'", label, vertexPath.c_str());
		ok = false;
	}
	if (!FileSystem::ReadDiskText(fragmentPath, fragmentSource)) {
		LOG_ERROR("[OpenGL] No se pudo leer el Fragment Shader (%s): '%s'", label, fragmentPath.c_str());
		ok = false;
	}
	if (!ok) return 0;

	return BuildProgram(vertexSource.c_str(), fragmentSource.c_str(), label, vertexPath, fragmentPath);
}

Render::Render() : Module()
{
	name = "render";
	background.r = 0;
	background.g = 0;
	background.b = 125;
	background.a = 255;
}

Render::~Render()
{
}

bool Render::Awake()
{
	LOG("Initializing OpenGL renderer");

	EnableOpenGLDebugOutput();

	// Enable Depth Test
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);

	// Face Culling
	glEnable(GL_CULL_FACE);
	glCullFace(GL_BACK);
	glFrontFace(GL_CCW); // Counter-Clockwise

	// Alpha
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	// V-Sync: Render es el único dueño de este estado
	SetVSync(settings.vsync);

	return true;
}

bool Render::Start() {
	LOG("render start");

	// GLSL en EditorResources/Shaders/<nombre>.vert y .frag; un programa que falla queda en 0 y su pase no se dibuja
	shaderProgram = BuildProgramFromFiles("scene", "Scene");

	/////////////////////  Line Shader (grid, ejes, normales y contorno de selección) /////////////////////////////
	lineShaderProgram = BuildProgramFromFiles("line", "Line");

	/////////////////////  Single Color Shader (Stencil Outline) /////////////////////////////
	singleColorShaderProgram = BuildProgramFromFiles("single_color", "SingleColor");

	///////////////////////////////////// Z Buffer //////////////////////////////////////////////////////////////
	depthDebugProgram = BuildProgramFromFiles("depth_linearizer", "DepthLinearizer");
	du.nearPlane = UniformLocation(depthDebugProgram, "nearPlane");
	du.farPlane = UniformLocation(depthDebugProgram, "farPlane");
	du.depthMap = UniformLocation(depthDebugProgram, "depthMap");

	// Cuadrilátero para renderizar en pantalla completa el shader
	float quadVertices[] = {
		-1.0f,  1.0f,  0.0f, 1.0f,
		-1.0f, -1.0f,  0.0f, 0.0f,
		 1.0f, -1.0f,  1.0f, 0.0f,

		-1.0f,  1.0f,  0.0f, 1.0f,
		 1.0f, -1.0f,  1.0f, 0.0f,
		 1.0f,  1.0f,  1.0f, 1.0f
	};

	glGenVertexArrays(1, &depthDebugVAO);
	glGenBuffers(1, &depthDebugVBO);
	glBindVertexArray(depthDebugVAO);
	glBindBuffer(GL_ARRAY_BUFFER, depthDebugVBO);
	glBufferData(GL_ARRAY_BUFFER, sizeof(quadVertices), quadVertices, GL_STATIC_DRAW);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
	glBindVertexArray(0);

	/////////////////////  Gizmos (AABB, frustum, Octree, rayo: color por vértice, una sola llamada) /////////////
	gizmoProgram = BuildProgramFromFiles("gizmos", "Gizmos");
	gizmoViewProjection = UniformLocation(gizmoProgram, "viewProjection");

	glGenVertexArrays(1, &gizmoVAO);
	glGenBuffers(1, &gizmoVBO);
	glBindVertexArray(gizmoVAO);
	glBindBuffer(GL_ARRAY_BUFFER, gizmoVBO);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GizmoVertex), (void*)offsetof(GizmoVertex, position));
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GizmoVertex), (void*)offsetof(GizmoVertex, color));
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	gizmoLines.reserve(INITIAL_DEBUG_BUFFER_CAPACITY);

	////////////////////////////////////////////////////////////////////////////////////////////////////////

	// Ubicaciones de uniforms: se consultan una sola vez
	u.model = UniformLocation(shaderProgram, "model");
	u.view = UniformLocation(shaderProgram, "view");
	u.projection = UniformLocation(shaderProgram, "projection");
	u.color = UniformLocation(shaderProgram, "uColor");
	u.useTexture = UniformLocation(shaderProgram, "uUseTexture");
	u.texture = UniformLocation(shaderProgram, "uTexture");
	u.lighting = UniformLocation(shaderProgram, "uLighting");

	lu.model = UniformLocation(lineShaderProgram, "model");
	lu.view = UniformLocation(lineShaderProgram, "view");
	lu.projection = UniformLocation(lineShaderProgram, "projection");
	lu.color = UniformLocation(lineShaderProgram, "uLineColor");

	scu.model = UniformLocation(singleColorShaderProgram, "model");
	scu.view = UniformLocation(singleColorShaderProgram, "view");
	scu.projection = UniformLocation(singleColorShaderProgram, "projection");
	scu.color = UniformLocation(singleColorShaderProgram, "uColor");
	scu.outlineWidth = UniformLocation(singleColorShaderProgram, "outlineWidth");

	// Buffers persistentes para el dibujo de depuración
	glGenVertexArrays(1, &debugVAO);
	glGenBuffers(1, &debugVBO);
	glBindVertexArray(debugVAO);
	glBindBuffer(GL_ARRAY_BUFFER, debugVBO);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);

	// Inicializar geometría persistente de Grid y Axis
	CreateGridResources();

	int width = Engine::GetInstance().window->GetWidth();
	int height = Engine::GetInstance().window->GetHeight();
	viewportWidth = width > 0 ? width : 800;
	viewportHeight = height > 0 ? height : 600;
	CreateFramebuffer(viewportWidth, viewportHeight);

	gameViewportWidth = viewportWidth;
	gameViewportHeight = viewportHeight;
	CreateGameFramebuffer(gameViewportWidth, gameViewportHeight);

	return true;
}

void Render::CreateGridResources()
{
	// Rejilla infinita: un cuadrado a pantalla completa; cada píxel deshace vista y proyección y corta el rayo con el
	// plano. Las líneas miden ~1 píxel (fwidth), el espaciado (1, 10, 100...) depende de la distancia y se desvanecen
	gridProgram = BuildProgramFromFiles("infinite_grid", "InfiniteGrid");
	gu.invViewProjection = UniformLocation(gridProgram, "invViewProjection");
	gu.viewProjection = UniformLocation(gridProgram, "viewProjection");
	gu.planeAxis = UniformLocation(gridProgram, "planeAxis");
	gu.fadeOrigin = UniformLocation(gridProgram, "fadeOrigin");
	gu.fadeDistance = UniformLocation(gridProgram, "fadeDistance");
	gu.lodHeight = UniformLocation(gridProgram, "lodHeight");
	gu.cellSize = UniformLocation(gridProgram, "cellSize");

	LOG("[Render] Grid infinita (shader) creada");
}

void Render::DestroyGridResources()
{
	if (gridProgram != 0) { glDeleteProgram(gridProgram); gridProgram = 0; }
}

void Render::DrawInfiniteGrid(const glm::mat4& view, const glm::mat4& projection)
{
	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* cameraObj = scene ? scene->GetEditorCameraObject() : nullptr;
	const CameraComponent* camera = cameraObj ? cameraObj->GetComponent<CameraComponent>() : nullptr;
	if (camera == nullptr || gridProgram == 0 || depthDebugVAO == 0) return;

	// En las vistas ortográficas laterales el suelo se ve de canto: se usa el plano que mira a la cámara
	int planeAxis = 0;
	if (camera->IsOrthographic())
	{
		const glm::vec3 a = glm::abs(camera->GetFront());
		if (a.z > a.y && a.z > a.x) planeAxis = 1;
		else if (a.x > a.y && a.x > a.z) planeAxis = 2;
	}

	const glm::vec3 cameraPos = camera->GetWorldPosition();
	const float halfHeight = camera->GetOrbitDistance() * std::tan(glm::radians(camera->fov) * 0.5f);
	float lodHeight = 0.0f;
	glm::vec3 fadeOrigin = cameraPos;
	float fadeDistance = 0.0f;
	if (camera->IsOrthographic())
	{
		// Unas 20 celdas pequeñas en el alto de la vista; con 1,5 x el alto quedaban una o dos líneas al alejarse
		lodHeight = halfHeight * 0.45f;
		// El fundido se mide dentro del plano: el pivote puede estar lejos de él en la dirección de la vista
		fadeOrigin = camera->GetPivot();
		if (planeAxis == 0) fadeOrigin.y = 0.0f; else if (planeAxis == 1) fadeOrigin.z = 0.0f; else fadeOrigin.x = 0.0f;
		fadeDistance = std::max(halfHeight * 16.0f, 20.0f) * settings.gridFadeScale;
	}
	else
	{
		const float planeCoord = (planeAxis == 0) ? cameraPos.y : ((planeAxis == 1) ? cameraPos.z : cameraPos.x);
		lodHeight = std::abs(planeCoord);
		const float effectiveFar = std::max({ camera->farPlane, camera->GetOrbitDistance() * 4.0f, 30.0f });
		fadeDistance = std::clamp(std::max(lodHeight, camera->GetOrbitDistance()) * 25.0f * settings.gridFadeScale, 10.0f, effectiveFar);
	}

	const glm::mat4 viewProjection = projection * view;
	glUseProgram(gridProgram);
	glUniformMatrix4fv(gu.invViewProjection, 1, GL_FALSE, glm::value_ptr(glm::inverse(viewProjection)));
	glUniformMatrix4fv(gu.viewProjection, 1, GL_FALSE, glm::value_ptr(viewProjection));
	glUniform1i(gu.planeAxis, planeAxis);
	glUniform3fv(gu.fadeOrigin, 1, glm::value_ptr(fadeOrigin));
	glUniform1f(gu.fadeDistance, fadeDistance);
	glUniform1f(gu.lodHeight, lodHeight);
	glUniform1f(gu.cellSize, std::max(settings.gridCellSize, 0.01f));

	// Transparente, con test de profundidad pero sin escribirla
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	glDisable(GL_CULL_FACE);
	glDisable(GL_STENCIL_TEST);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glDepthMask(GL_FALSE);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	glBindVertexArray(depthDebugVAO);
	glDrawArrays(GL_TRIANGLES, 0, 6);
	glBindVertexArray(0);

	glDepthMask(GL_TRUE);
	glDepthFunc(GL_LESS);
	glDisable(GL_BLEND);
	if (settings.cullFace) glEnable(GL_CULL_FACE);
}

void Render::SetViewportSize(int width, int height)
{
	if (width > 0 && height > 0)
	{
		viewportWidth = width;
		viewportHeight = height;
	}
}

void Render::SetGameViewportSize(int width, int height)
{
	if (width > 0 && height > 0)
	{
		gameViewportWidth = width;
		gameViewportHeight = height;
	}
}

void Render::DestroyGameFramebuffer()
{
	if (gameFramebuffer != 0) { glDeleteFramebuffers(1, &gameFramebuffer); gameFramebuffer = 0; }
	if (gameTextureColorbuffer != 0) { glDeleteTextures(1, &gameTextureColorbuffer); gameTextureColorbuffer = 0; }
	if (gameDepthTextureBuffer != 0) { glDeleteTextures(1, &gameDepthTextureBuffer); gameDepthTextureBuffer = 0; }
	gameFboComplete = false;
}

void Render::CreateGameFramebuffer(int width, int height)
{
	if (width <= 0 || height <= 0) return;

	gameFboWidth = width;
	gameFboHeight = height;

	DestroyGameFramebuffer();

	glGenFramebuffers(1, &gameFramebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, gameFramebuffer);

	glGenTextures(1, &gameTextureColorbuffer);
	glBindTexture(GL_TEXTURE_2D, gameTextureColorbuffer);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gameTextureColorbuffer, 0);

	glGenTextures(1, &gameDepthTextureBuffer);
	glBindTexture(GL_TEXTURE_2D, gameDepthTextureBuffer);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, width, height, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, gameDepthTextureBuffer, 0);

	gameFboComplete = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Render::DestroyFramebuffer()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (framebuffer != 0) { glDeleteFramebuffers(1, &framebuffer); framebuffer = 0; }
	if (textureColorbuffer != 0) { glDeleteTextures(1, &textureColorbuffer); textureColorbuffer = 0; }
	if (depthTextureBuffer != 0) { glDeleteTextures(1, &depthTextureBuffer); depthTextureBuffer = 0; }
	if (linearDepthTexture != 0) { glDeleteTextures(1, &linearDepthTexture); linearDepthTexture = 0; } // <- Añadido
	fboComplete = false;
}

void Render::CreateFramebuffer(int width, int height)
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (width <= 0 || height <= 0) return;

	fboWidth = width;
	fboHeight = height;

	DestroyFramebuffer();

	glGenFramebuffers(1, &framebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);

	// 1. Textura de Color principal
	glGenTextures(1, &textureColorbuffer);
	glBindTexture(GL_TEXTURE_2D, textureColorbuffer);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureColorbuffer, 0);

	// 2. Textura del Depth Buffer nativo de OpenGL
	glGenTextures(1, &depthTextureBuffer);
	glBindTexture(GL_TEXTURE_2D, depthTextureBuffer);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, width, height, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depthTextureBuffer, 0);

	// 3. Textura de Color procesada (Z-Buffer Lineal para ImGui)
	glGenTextures(1, &linearDepthTexture);
	glBindTexture(GL_TEXTURE_2D, linearDepthTexture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

	GLenum fbStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	fboComplete = (fbStatus == GL_FRAMEBUFFER_COMPLETE);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool Render::PreUpdate()
{
#ifdef _DEBUG
	ZoneScoped;
#endif
	if (viewportVisible && viewportWidth > 0 && viewportHeight > 0)
	{
		if (viewportWidth != fboWidth || viewportHeight != fboHeight)
		{
			CreateFramebuffer(viewportWidth, viewportHeight);
		}
	}
	if (gameViewportVisible && gameViewportWidth > 0 && gameViewportHeight > 0)
	{
		if (gameViewportWidth != gameFboWidth || gameViewportHeight != gameFboHeight)
		{
			CreateGameFramebuffer(gameViewportWidth, gameViewportHeight);
		}
	}
	return true;
}

bool Render::Update(float dt)
{
#ifdef _DEBUG
	ZoneScoped;
#endif
	if (viewportVisible)
	{
		RenderScene();
	}
	if (gameViewportVisible)
	{
		RenderGame();
	}

	BindDefaultFramebuffer();
	return true;
}

void Render::BindDefaultFramebuffer()
{
	// La UI se dibuja en el framebuffer por defecto
	glBindFramebuffer(GL_FRAMEBUFFER, 0);

	int winW = Engine::GetInstance().window->GetWidth();
	int winH = Engine::GetInstance().window->GetHeight();
	glViewport(0, 0, winW > 0 ? winW : 800, winH > 0 ? winH : 600);

	// Estados que afectarían a ImGui
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_POLYGON_OFFSET_LINE);

	glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}

CullingStats Render::CollectVisibleObjects(const glm::mat4& cullViewProj, bool frustumCulling)
{
	visibleObjects.clear();
	CullingStats stats;
	Scene* scene = Engine::GetInstance().scene.get();
	if (!scene) return stats;

	if (frustumCulling)
	{
		scene->CollectVisible(Frustum(cullViewProj), visibleObjects, &stats);
	}
	else
	{
		scene->CollectRenderables(visibleObjects);
		stats.totalMeshObjects = stats.visibleObjects = static_cast<int>(visibleObjects.size());
	}
	return stats;
}

void Render::DrawObjects(const std::vector<GameObject*>& objects, const glm::vec3& cameraPosition)
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	opaqueItems.clear();
	transparentItems.clear();
	for (GameObject* go : objects)
	{
		const glm::mat4 worldMatrix = go->GetWorldMatrix();
		MaterialComponent* mat = go->GetComponent<MaterialComponent>();
		if (mat && mat->IsActive() && mat->HasTransparentAlpha())
		{
			const glm::vec3 toCamera = cameraPosition - glm::vec3(worldMatrix[3]);
			transparentItems.push_back({ go, worldMatrix, glm::dot(toCamera, toCamera) });
		}
		else
		{
			opaqueItems.push_back({ go, worldMatrix, 0.0f });
		}
	}

	// Transparentes de más lejano a más cercano (Back-to-Front)
	std::sort(transparentItems.begin(), transparentItems.end(), [](const RenderItem& a, const RenderItem& b) {
		return a.distanceSq > b.distanceSq;
		});

	// Opacos: escriben en el Depth Buffer
	glDepthMask(GL_TRUE);
	for (const RenderItem& item : opaqueItems)
	{
		DrawSingleGameObject(item.go, item.modelMatrix);
	}

	// Transparentes: blending y sin escribir profundidad
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_FALSE);
	for (const RenderItem& item : transparentItems)
	{
		DrawSingleGameObject(item.go, item.modelMatrix);
	}
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
}

void Render::RenderScene()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (framebuffer == 0 || fboWidth <= 0 || fboHeight <= 0) return;

	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	glViewport(0, 0, fboWidth, fboHeight);

	// Configuración de Stencil y Clear
	glEnable(GL_STENCIL_TEST);
	glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

	glClearColor(
		background.r / 255.0f,
		background.g / 255.0f,
		background.b / 255.0f,
		background.a / 255.0f
	);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

	if (settings.depthTest) glEnable(GL_DEPTH_TEST);
	else glDisable(GL_DEPTH_TEST);

	if (settings.cullFace) glEnable(GL_CULL_FACE);
	else glDisable(GL_CULL_FACE);

	if (settings.shading == ShadingMode::Wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
	else glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

	glUseProgram(shaderProgram);

	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* cameraObj = scene ? scene->GetEditorCameraObject() : nullptr;
	CameraComponent* camera = cameraObj ? cameraObj->GetComponent<CameraComponent>() : nullptr;

	glm::mat4 view = glm::mat4(1.0f);
	glm::mat4 projection = glm::mat4(1.0f);
	glm::vec3 cameraPos = glm::vec3(0.0f);

	if (camera) {
		float aspectRatio = (fboHeight > 0) ? (float)fboWidth / (float)fboHeight : 1.0f;
		view = camera->GetViewMatrix();
		projection = camera->GetProjectionMatrix(aspectRatio);
		cameraPos = camera->GetWorldPosition();
	}

	// Sin programa Scene no se dibujan las mallas (sin programa activo glUniform da GL_INVALID_OPERATION)
	if (shaderProgram != 0) {
		glUniformMatrix4fv(u.view, 1, GL_FALSE, glm::value_ptr(view));
		glUniformMatrix4fv(u.projection, 1, GL_FALSE, glm::value_ptr(projection));
		glUniform1i(u.lighting, settings.lighting ? 1 : 0);
		glUniform1i(u.texture, 0);
	}

	// -------------------------------------------------------------------------
	// Frustum culling (con la Main Camera si se pide) y dibujo
	// -------------------------------------------------------------------------
	glm::mat4 cullViewProj = projection * view;
	bool frustumCulling = settings.editorFrustumCulling;
	if (settings.cullingPreview && scene)
	{
		GameObject* gameCamObj = scene->GetGameCameraObject();
		CameraComponent* gameCam = (gameCamObj && gameCamObj->IsActiveInHierarchy()) ? gameCamObj->GetComponent<CameraComponent>() : nullptr;
		if (gameCam)
		{
			cullViewProj = gameCam->GetProjectionMatrix(GetGameAspectRatio()) * gameCam->GetViewMatrix();
			frustumCulling = gameCam->frustumCulling;
		}
	}

	stats.scene = CollectVisibleObjects(cullViewProj, frustumCulling);
	if (shaderProgram != 0) DrawObjects(visibleObjects, cameraPos);
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

	// "Shaded Wireframe": las aristas de las mallas encima del sombreado
	if (settings.shading == ShadingMode::ShadedWireframe)
	{
		DrawShadedWireframe(visibleObjects, view, projection);
	}

	// -------------------------------------------------------------------------
	// PASE DE LINEARIZACIÓN DEL Z-BUFFER (Para ImGui)
	// -------------------------------------------------------------------------
	if (settings.showDepthBuffer && linearDepthTexture != 0 && depthTextureBuffer != 0 && depthDebugProgram != 0)
	{
		// 1. Guardar estados actuales para no contaminar el pipeline
		GLboolean depthTestWasEnabled = glIsEnabled(GL_DEPTH_TEST);

		// 2. Apuntar temporalmente el FBO a la textura del Z-Buffer
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, linearDepthTexture, 0);

		glDisable(GL_DEPTH_TEST);
		glUseProgram(depthDebugProgram);

		float nearP = camera ? camera->nearPlane : 0.1f;
		float farP = camera ? camera->farPlane : 100.0f;

		glUniform1f(du.nearPlane, nearP);
		glUniform1f(du.farPlane, farP);

		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, depthTextureBuffer);
		glUniform1i(du.depthMap, 0);

		glBindVertexArray(depthDebugVAO);
		glDrawArrays(GL_TRIANGLES, 0, 6);
		glBindVertexArray(0);

		// 3. RESTAURACIÓN STRICTA: Volver a conectar la textura de color principal a la escena
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureColorbuffer, 0);

		// 4. Restaurar el estado previo de Depth Test
		if (depthTestWasEnabled) {
			glEnable(GL_DEPTH_TEST);
		}
	}
	else if (linearDepthTexture != 0)
	{
		// Aseguramos que el FBO siempre vuelva a la textura de color original aunque showDepthBuffer se apague
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureColorbuffer, 0);
	}

	// -------------------------------------------------------------------------
	// Grid, Debug (contorno y normales) y gizmos (AABB, frustum, Octree, rayo)
	// -------------------------------------------------------------------------

	if (settings.showGrid) DrawInfiniteGrid(view, projection);
	DrawDebug(view, projection);
	DrawSceneGizmos(projection * view);

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}


bool Render::PostUpdate()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	SDL_Window* window = Engine::GetInstance().window->GetWindow();
	SDL_GL_SwapWindow(window);

	return true;
}

bool Render::CleanUp()
{
	DestroyFramebuffer();
	DestroyGameFramebuffer();
	DestroyGridResources();

	if (debugVBO != 0) { glDeleteBuffers(1, &debugVBO); debugVBO = 0; }
	if (debugVAO != 0) { glDeleteVertexArrays(1, &debugVAO); debugVAO = 0; }
	debugVBOCapacityBytes = 0;
	debugVertexLines.clear();
	debugVertexLines.shrink_to_fit();
	debugFaceLines.clear();
	debugFaceLines.shrink_to_fit();

	if (gizmoVBO != 0) { glDeleteBuffers(1, &gizmoVBO); gizmoVBO = 0; }
	if (gizmoVAO != 0) { glDeleteVertexArrays(1, &gizmoVAO); gizmoVAO = 0; }
	gizmoVBOCapacityBytes = 0;
	gizmoLines.clear();
	gizmoLines.shrink_to_fit();

	if (shaderProgram != 0) { glDeleteProgram(shaderProgram); shaderProgram = 0; }
	if (lineShaderProgram != 0) { glDeleteProgram(lineShaderProgram); lineShaderProgram = 0; }
	if (singleColorShaderProgram != 0) { glDeleteProgram(singleColorShaderProgram); singleColorShaderProgram = 0; }
	if (gizmoProgram != 0) { glDeleteProgram(gizmoProgram); gizmoProgram = 0; }
	if (depthDebugProgram != 0) { glDeleteProgram(depthDebugProgram); depthDebugProgram = 0; }
	if (depthDebugVBO != 0) { glDeleteBuffers(1, &depthDebugVBO); depthDebugVBO = 0; }
	if (depthDebugVAO != 0) { glDeleteVertexArrays(1, &depthDebugVAO); depthDebugVAO = 0; }

	LOG("[Render] Recursos OpenGL liberados (FBO, RBO, textura de color, shaders, buffers de depuración y Grid)");
	return true;
}

void Render::SetBackgroundColor(SDL_Color color)
{
	background = color;
}

void Render::SetSettings(const RenderSettings& newSettings)
{
	const bool vsyncChanged = (newSettings.vsync != settings.vsync);
	settings = newSettings;
	if (vsyncChanged)
	{
		SetVSync(settings.vsync);
	}
}

void Render::SetVSync(bool enabled)
{
	settings.vsync = enabled;
	if (!SDL_GL_SetSwapInterval(enabled ? 1 : 0))
	{
		LOG_WARNING("[OpenGL] No se pudo cambiar el V-Sync: %s", SDL_GetError());
		return;
	}
	LOG("[OpenGL] V-Sync %s", enabled ? "Habilitado (1)" : "Deshabilitado (0)");
}

void Render::DrawSingleGameObject(GameObject* go, const glm::mat4& worldMatrix)
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (!go || !go->IsActive()) return;

	MeshComponent* mesh = go->GetComponent<MeshComponent>();
	MaterialComponent* material = go->GetComponent<MaterialComponent>();

	if (mesh && mesh->IsActive() && mesh->GetPrimitive()) 
	{
		glUniformMatrix4fv(u.model, 1, GL_FALSE, glm::value_ptr(worldMatrix));

		glActiveTexture(GL_TEXTURE0);
		if (material && material->IsActive()) 
		{
			unsigned int texId = material->GetActiveTextureID();
			glUniform4fv(u.color, 1, glm::value_ptr(material->GetColor()));
			if (texId != 0) 
			{
				glBindTexture(GL_TEXTURE_2D, texId);
				glUniform1i(u.useTexture, 1);
			}
			else 
			{
				glUniform1i(u.useTexture, 0);
				glBindTexture(GL_TEXTURE_2D, 0);
			}
		}
		else 
		{
			glUniform4f(u.color, 0.8f, 0.8f, 0.8f, 1.0f);
			glUniform1i(u.useTexture, 0);
			glBindTexture(GL_TEXTURE_2D, 0);
		}

		Scene* scene = Engine::GetInstance().scene.get();
		bool isSelected = (scene != nullptr && settings.highlightSelection && scene->IsInSelectedHierarchy(go));

		// Configurar Stencil para la selección (Aplica tanto a opacos como a transparentes)
		if (isSelected)
		{
			glEnable(GL_STENCIL_TEST);
			glStencilFunc(GL_ALWAYS, 1, 0xFF); // Siempre pasa y escribe 1
			glStencilMask(0xFF);                // Habilita escritura en el stencil buffer
			glStencilOp(GL_KEEP, GL_REPLACE, GL_REPLACE);
		}

		// Una escala negativa (p. ej. un nodo espejado del FBX) invierte el orden de los triángulos
		const bool mirrored = glm::determinant(glm::mat3(worldMatrix)) < 0.0f;
		if (mirrored) glFrontFace(GL_CW);
		mesh->GetPrimitive()->Draw();
		if (mirrored) glFrontFace(GL_CCW);

		if (isSelected)
		{
			glStencilMask(0x00);
			glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
		}
	}
}
// -----------------------------------------------------------------------------
// Dibujo de depuración
// -----------------------------------------------------------------------------
void Render::DrawDebug(const glm::mat4& view, const glm::mat4& projection)
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Scene* scene = Engine::GetInstance().scene.get();
	GameObject* selected = scene ? scene->GetSelected() : nullptr;

	const bool wantNormals = settings.normals != NormalsMode::None && lineShaderProgram != 0;
	const bool wantOutline = settings.highlightSelection && scene != nullptr && scene->HasSelection();
	if (!wantNormals && !wantOutline) return;

	if (wantOutline)
	{
		DrawSelectionOutline(scene->GetTopLevelSelection(), selected, view, projection);
	}

	if (wantNormals)
	{
		glUseProgram(lineShaderProgram);
		glUniformMatrix4fv(lu.view, 1, GL_FALSE, glm::value_ptr(view));
		glUniformMatrix4fv(lu.projection, 1, GL_FALSE, glm::value_ptr(projection));

		// Limpiamos los elementos pero reservamos la memoria previamente para evitar reallocations
		debugVertexLines.clear();
		debugFaceLines.clear();

		// Reserva estimada para evitar petar la RAM con push_back() en cada frame
		debugVertexLines.reserve(10000);
		debugFaceLines.reserve(10000);

		if (settings.normalsAllObjects)
		{
			CollectNormals(scene->GetRoot(), glm::mat4(1.0f));
		}
		else if (selected)
		{
			glm::mat4 parentWorld = selected->GetParent() ? selected->GetParent()->GetWorldMatrix() : glm::mat4(1.0f);
			CollectNormals(selected, parentWorld);
		}

		const size_t vertexBytes = debugVertexLines.size() * sizeof(float);
		const size_t faceBytes = debugFaceLines.size() * sizeof(float);
		const size_t totalBytes = vertexBytes + faceBytes;

		if (totalBytes > 0)
		{
			glBindVertexArray(debugVAO);
			glBindBuffer(GL_ARRAY_BUFFER, debugVBO);

			// Reasignar buffer dinámico de OpenGL solo si la capacidad actual no es suficiente
			if (totalBytes > debugVBOCapacityBytes)
			{
				debugVBOCapacityBytes = totalBytes * 2;
				glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)debugVBOCapacityBytes, nullptr, GL_DYNAMIC_DRAW);
			}

			if (vertexBytes > 0)
				glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)vertexBytes, debugVertexLines.data());
			if (faceBytes > 0)
				glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)vertexBytes, (GLsizeiptr)faceBytes, debugFaceLines.data());

			glUniformMatrix4fv(lu.model, 1, GL_FALSE, glm::value_ptr(glm::mat4(1.0f)));
			glLineWidth(1.5f);

			const GLsizei vertexCount = (GLsizei)(debugVertexLines.size() / 3);
			const GLsizei faceCount = (GLsizei)(debugFaceLines.size() / 3);

			if (vertexCount > 0)
			{
				glUniform3f(lu.color, 1.0f, 1.0f, 0.0f); // Amarillo: vértices
				glDrawArrays(GL_LINES, 0, vertexCount);
			}
			if (faceCount > 0)
			{
				glUniform3f(lu.color, 0.0f, 1.0f, 1.0f); // Cian: caras
				glDrawArrays(GL_LINES, vertexCount, faceCount);
			}

			glBindVertexArray(0);
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		}
	}
}

void Render::AddGizmoLine(const glm::vec3& a, const glm::vec3& b, const glm::vec3& color)
{
	gizmoLines.push_back({ a, color });
	gizmoLines.push_back({ b, color });
}

void Render::AddGizmoBox(const std::array<glm::vec3, 8>& corners, const glm::vec3& color)
{
	// Esquinas ordenadas por bits (X, Y, Z): cada arista une dos esquinas que difieren en un solo bit
	static const int edges[12][2] = {
		{ 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 },
		{ 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 },
		{ 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
	};
	for (const auto& edge : edges)
	{
		AddGizmoLine(corners[edge[0]], corners[edge[1]], color);
	}
}

float Render::GetGameAspectRatio() const
{
	if (gameFboWidth > 0 && gameFboHeight > 0) return (float)gameFboWidth / (float)gameFboHeight;
	return (fboHeight > 0) ? (float)fboWidth / (float)fboHeight : 1.0f;
}

void Render::DrawSceneGizmos(const glm::mat4& viewProjection)
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	Scene* scene = Engine::GetInstance().scene.get();
	if (!scene) return;

	gizmoLines.clear();

	GameObject* gameCamObj = scene->GetGameCameraObject();
	const CameraComponent* gameCam = (gameCamObj && gameCamObj->IsActiveInHierarchy()) ? gameCamObj->GetComponent<CameraComponent>() : nullptr;
	const Frustum gameFrustum = gameCam ? gameCam->GetFrustum(GetGameAspectRatio()) : Frustum();

	// 1. Nodos del Octree (cian)
	if (settings.drawOctree)
	{
		gizmoBoxes.clear();
		scene->GetOctree().CollectNodeBoxes(gizmoBoxes);
		for (const AABB& box : gizmoBoxes) AddGizmoBox(box.GetCorners(), glm::vec3(0.20f, 0.80f, 1.0f));
	}

	// 2. AABB de las mallas: verde si la ve la Main Camera, rojo si no (gris sin Main Camera)
	if (settings.drawAABB)
	{
		gizmoObjects.clear();
		scene->CollectRenderables(gizmoObjects);
		for (const GameObject* object : gizmoObjects)
		{
			const AABB box = object->GetWorldAABB();
			glm::vec3 color(0.75f, 0.75f, 0.75f);
			if (gameFrustum.IsValid()) color = gameFrustum.IsVisible(box) ? glm::vec3(0.15f, 0.95f, 0.30f) : glm::vec3(1.0f, 0.25f, 0.25f);
			AddGizmoBox(box.GetCorners(), color);
		}
	}

	// 3. Caja de cada seleccionado con sus hijos (amarillo)
	if (settings.drawSelectedAABB)
	{
		for (const GameObject* object : scene->GetTopLevelSelection())
		{
			const AABB box = object->GetHierarchyAABB();
			if (box.IsValid()) AddGizmoBox(box.GetCorners(), glm::vec3(1.0f, 0.95f, 0.15f));
		}
	}

	// 4. Frustum de la Main Camera (ámbar) y de las otras cámaras seleccionadas (gris)
	if ((settings.drawFrustum || settings.cullingPreview) && gameFrustum.IsValid())
	{
		AddGizmoBox(gameFrustum.GetCorners(), glm::vec3(1.0f, 0.85f, 0.20f));
	}
	if (settings.drawFrustum)
	{
		for (const GameObject* object : scene->GetSelection())
		{
			const CameraComponent* camera = object->GetComponent<CameraComponent>();
			if (object == gameCamObj || camera == nullptr || !object->IsActiveInHierarchy()) continue;
			const Frustum frustum = camera->GetFrustum(GetGameAspectRatio());
			if (frustum.IsValid()) AddGizmoBox(frustum.GetCorners(), glm::vec3(0.80f, 0.80f, 0.80f));
		}
	}

	// 5. Último rayo del picking (magenta)
	if (settings.drawPickRay && scene->HasLastPickRay())
	{
		const Ray& ray = scene->GetLastPickRay();
		AddGizmoLine(ray.origin, ray.GetPoint(scene->GetLastPickRayLength()), glm::vec3(1.0f, 0.25f, 1.0f));
	}

	FlushGizmoLines(viewProjection);
}

void Render::FlushGizmoLines(const glm::mat4& viewProjection)
{
	if (gizmoLines.empty() || gizmoProgram == 0 || gizmoVAO == 0) return;

	glDisable(GL_STENCIL_TEST);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);

	glBindVertexArray(gizmoVAO);
	glBindBuffer(GL_ARRAY_BUFFER, gizmoVBO);

	// La memoria de la GPU solo se vuelve a reservar cuando el buffer se queda pequeño
	const size_t bytes = gizmoLines.size() * sizeof(GizmoVertex);
	if (bytes > gizmoVBOCapacityBytes)
	{
		gizmoVBOCapacityBytes = bytes * 2;
		glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)gizmoVBOCapacityBytes, nullptr, GL_DYNAMIC_DRAW);
	}
	glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)bytes, gizmoLines.data());

	glUseProgram(gizmoProgram);
	glUniformMatrix4fv(gizmoViewProjection, 1, GL_FALSE, glm::value_ptr(viewProjection));

	glLineWidth(1.5f);
	glDrawArrays(GL_LINES, 0, (GLsizei)gizmoLines.size());
	glLineWidth(1.0f);

	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glDepthFunc(GL_LESS);
}

void Render::DrawShadedWireframe(const std::vector<GameObject*>& objects, const glm::mat4& view, const glm::mat4& projection)
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (singleColorShaderProgram == 0) return;

	glUseProgram(singleColorShaderProgram);
	glUniformMatrix4fv(scu.view, 1, GL_FALSE, glm::value_ptr(view));
	glUniformMatrix4fv(scu.projection, 1, GL_FALSE, glm::value_ptr(projection));
	glUniform1f(scu.outlineWidth, 0.0f);
	glUniform3f(scu.color, 0.08f, 0.08f, 0.09f);

	// Las aristas no tocan el stencil (lo usa el contorno de selección) y se adelantan un poco a la superficie
	glDisable(GL_STENCIL_TEST);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
	glEnable(GL_POLYGON_OFFSET_LINE);
	glPolygonOffset(-1.0f, -1.0f);

	for (GameObject* go : objects)
	{
		const MeshComponent* mesh = go->GetComponent<MeshComponent>();
		glUniformMatrix4fv(scu.model, 1, GL_FALSE, glm::value_ptr(go->GetWorldMatrix()));
		mesh->GetPrimitive()->Draw();
	}

	glDisable(GL_POLYGON_OFFSET_LINE);
	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
	glDepthFunc(GL_LESS);
	glEnable(GL_STENCIL_TEST);
}

void Render::CollectNormals(GameObject* rootGo, const glm::mat4& rootParentMatrix)
{
	if (!rootGo || !rootGo->IsActive()) return;

	struct NormalNode
	{
		GameObject* go;
		glm::mat4 parentMatrix;
	};

	std::stack<NormalNode> stack;
	stack.push({ rootGo, rootParentMatrix });

	while (!stack.empty())
	{
		NormalNode current = stack.top();
		stack.pop();

		GameObject* go = current.go;
		if (!go || !go->IsActive()) continue;

		glm::mat4 globalMatrix = current.parentMatrix;
		TransformComponent* transform = go->GetComponent<TransformComponent>();
		if (transform)
		{
			globalMatrix = current.parentMatrix * transform->GetLocalModelMatrix();
		}

		AppendNormals(go, globalMatrix);

		const std::vector<GameObject*>& children = go->GetChildren();
		for (size_t i = children.size(); i > 0; --i)
		{
			stack.push({ children[i - 1], globalMatrix });
		}
	}
}

void Render::AppendNormals(GameObject* go, const glm::mat4& worldMatrix)
{
	MeshComponent* mesh = go->GetComponent<MeshComponent>();
	if (!mesh || !mesh->IsActive() || !mesh->GetPrimitive()) return;

	const Primitive* prim = mesh->GetPrimitive();
	const bool wantVertex = (settings.normals == NormalsMode::Vertex || settings.normals == NormalsMode::Both);
	const bool wantFace = (settings.normals == NormalsMode::Face || settings.normals == NormalsMode::Both);

	// Longitud proporcional al tamaño del objeto en mundo
	const float maxScale = std::max({ glm::length(glm::vec3(worldMatrix[0])), glm::length(glm::vec3(worldMatrix[1])), glm::length(glm::vec3(worldMatrix[2])) });
	const float diagonal = glm::length(prim->GetBoundsMax() - prim->GetBoundsMin());
	const float normalLength = std::max(0.05f, 0.1f * diagonal * maxScale);

	// Matriz para transformar la normal correctamente (sin escalas deformadas)
	const glm::mat3 normalMatrix = glm::mat3(glm::transpose(glm::inverse(worldMatrix)));

	auto pushLine = [](std::vector<float>& buffer, const glm::vec3& a, const glm::vec3& b) {
		buffer.push_back(a.x); buffer.push_back(a.y); buffer.push_back(a.z);
		buffer.push_back(b.x); buffer.push_back(b.y); buffer.push_back(b.z);
	};

	if (wantVertex)
	{
		for (const Vertex& v : prim->GetVertices())
		{
			glm::vec3 worldPos = glm::vec3(worldMatrix * glm::vec4(v.position, 1.0f));
			glm::vec3 worldNormal = glm::normalize(normalMatrix * v.normal);
			pushLine(debugVertexLines, worldPos, worldPos + worldNormal * normalLength);
		}
	}

	if (wantFace)
	{
		for (const FaceData& f : prim->GetFaces())
		{
			glm::vec3 worldPos = glm::vec3(worldMatrix * glm::vec4(f.centroid, 1.0f));
			glm::vec3 worldNormal = glm::normalize(normalMatrix * f.normal);
			pushLine(debugFaceLines, worldPos, worldPos + worldNormal * normalLength);
		}
	}
}

void Render::DrawSelectionOutline(const std::vector<GameObject*>& roots, const GameObject* active, const glm::mat4& view, const glm::mat4& projection)
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (singleColorShaderProgram == 0) return;

	// El objeto activo y sus hijos con el color del contorno; el resto de la selección, algo más claro
	struct OutlineNode { GameObject* go; bool activeGroup; };
	std::stack<OutlineNode> stack;
	for (GameObject* root : roots)
	{
		if (root && root->IsActive()) stack.push({ root, root == active });
	}
	if (stack.empty()) return;

	glEnable(GL_STENCIL_TEST);
	glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
	glStencilMask(0x00);

	glDisable(GL_DEPTH_TEST);

	glUseProgram(singleColorShaderProgram);
	glUniformMatrix4fv(scu.view, 1, GL_FALSE, glm::value_ptr(view));
	glUniformMatrix4fv(scu.projection, 1, GL_FALSE, glm::value_ptr(projection));
	glUniform1f(scu.outlineWidth, 0.007f); // Grosor constante en pantalla (ajustable)
	const glm::vec3 otherColor = glm::mix(settings.outlineColor, glm::vec3(1.0f, 0.95f, 0.75f), 0.45f);

	while (!stack.empty())
	{
		const OutlineNode current = stack.top();
		stack.pop();

		GameObject* node = current.go;
		if (!node || !node->IsActive()) continue;

		MeshComponent* mesh = node->GetComponent<MeshComponent>();
		if (mesh && mesh->IsActive() && mesh->GetPrimitive())
		{
			glUniform3fv(scu.color, 1, glm::value_ptr(current.activeGroup ? settings.outlineColor : otherColor));
			glUniformMatrix4fv(scu.model, 1, GL_FALSE, glm::value_ptr(node->GetWorldMatrix()));
			mesh->GetPrimitive()->Draw();
		}

		const std::vector<GameObject*>& children = node->GetChildren();
		for (size_t i = children.size(); i > 0; --i)
		{
			stack.push({ children[i - 1], current.activeGroup || children[i - 1] == active });
		}
	}

	// Restaurar estados previos de OpenGL
	if (settings.cullFace) glEnable(GL_CULL_FACE);
	if (settings.depthTest) glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);

	glStencilMask(0xFF);
	glStencilFunc(GL_ALWAYS, 0, 0xFF);
	glDisable(GL_STENCIL_TEST);
}

void Render::RenderGame()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (gameFramebuffer == 0 || gameFboWidth <= 0 || gameFboHeight <= 0) return;

	glBindFramebuffer(GL_FRAMEBUFFER, gameFramebuffer);
	glViewport(0, 0, gameFboWidth, gameFboHeight);

	glClearColor(
		background.r / 255.0f,
		background.g / 255.0f,
		background.b / 255.0f,
		background.a / 255.0f
	);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

	Scene* scene = Engine::GetInstance().scene.get();
	// La cámara del display elegido (Display 1 = normalmente la Main Camera)
	GameObject* gameCameraObj = scene ? scene->GetCameraForDisplay(gameDisplay) : nullptr;
	CameraComponent* camera = gameCameraObj ? gameCameraObj->GetComponent<CameraComponent>() : nullptr;

	// Si ninguna cámara dibuja en ese display, dejamos el fondo limpio y salimos
	stats.game = CullingStats();
	if (!camera)
	{
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		return;
	}

	if (settings.depthTest) glEnable(GL_DEPTH_TEST);
	else glDisable(GL_DEPTH_TEST);

	if (settings.cullFace) glEnable(GL_CULL_FACE);
	else glDisable(GL_CULL_FACE);

	glPolygonMode(GL_FRONT_AND_BACK, GL_FILL); // La vista Game siempre se ve sólida

	glUseProgram(shaderProgram);

	float aspectRatio = (gameFboHeight > 0) ? (float)gameFboWidth / (float)gameFboHeight : 1.0f;
	glm::mat4 view = camera->GetViewMatrix();
	glm::mat4 projection = camera->GetProjectionMatrix(aspectRatio);
	glm::vec3 cameraPos = glm::vec3(gameCameraObj->GetWorldMatrix()[3]);

	if (shaderProgram != 0) {
		glUniformMatrix4fv(u.view, 1, GL_FALSE, glm::value_ptr(view));
		glUniformMatrix4fv(u.projection, 1, GL_FALSE, glm::value_ptr(projection));
		glUniform1i(u.lighting, settings.lighting ? 1 : 0);
		glUniform1i(u.texture, 0);
	}

	stats.game = CollectVisibleObjects(projection * view, camera->frustumCulling);

	// Desactivamos temporalmente el highlight de selección para no ensuciar el stencil en la vista Game
	bool prevHighlight = settings.highlightSelection;
	settings.highlightSelection = false;

	if (shaderProgram != 0) DrawObjects(visibleObjects, cameraPos);

	settings.highlightSelection = prevHighlight;

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}