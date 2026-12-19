#include "Scene.h"

#include "../Engine.h"
#include "../FileSystem/FileSystem.h"
#include "../Window/Window.h"
#include "../Render/Render.h"
#include "../Input/Input.h"
#include "../../Utils/Log.h"
#include "../../Utils/PerfTimer.h"
#include "GameObjects/Components/TransformComponent.h"
#include "GameObjects/Components/MeshComponent.h"
#include "GameObjects/Components/MaterialComponent.h"
#include "GameObjects/Components/CameraComponent.h"
#include "../Render/Primitives/GeometryGenerator.h"

#include "../ResourceManagement/Importers/ImporterManager.h"
#include "../ResourceManagement/ResourceManager.h"
#include "../ResourceManagement/ResourceModel.h"

#include "../Geometry/AABB.h"

#include <unordered_set>
#include <algorithm>
#include <filesystem>
#include <utility>
#include <stack>

#ifdef _DEBUG
#include <tracy/Tracy.hpp>
#endif

namespace
{
	// Con más cifras el índice no cabe con holgura en un long long: ese "(n)" se trata como parte del nombre
	constexpr size_t MAX_NAME_INDEX_DIGITS = 18;

	// Longitud del nombre sin un sufijo final " (n)" (n solo cifras) y el índice en outIndex; sin sufijo, la longitud entera
	size_t NameBaseLength(const std::string& name, long long& outIndex)
	{
		const size_t size = name.size();
		if (size < 4 || name[size - 1] != ')') return size;

		size_t digitsBegin = size - 1;
		while (digitsBegin > 0 && size - 1 - digitsBegin <= MAX_NAME_INDEX_DIGITS && name[digitsBegin - 1] >= '0' && name[digitsBegin - 1] <= '9')
		{
			--digitsBegin;
		}
		const size_t digits = size - 1 - digitsBegin;
		if (digits == 0 || digits > MAX_NAME_INDEX_DIGITS || digitsBegin < 2 || name[digitsBegin - 1] != '(' || name[digitsBegin - 2] != ' ')
		{
			return size;
		}

		long long index = 0;
		for (size_t i = digitsBegin; i < size - 1; ++i) index = index * 10 + (name[i] - '0');
		outIndex = index;
		return digitsBegin - 2;
	}

	// Una pasada por la escena comparando caracteres, sin copiar nombres ni reservar memoria:
	// baseUsed = algún objeto se llama 'base'; devuelve el mayor n de los "base (n)" (-1 si no hay ninguno)
	long long FindHighestNameIndex(const std::vector<std::unique_ptr<GameObject>>& entities, const std::string& base, bool& baseUsed)
	{
		baseUsed = false;
		long long highest = -1;
		for (const std::unique_ptr<GameObject>& entity : entities)
		{
			const std::string& name = entity->GetName();
			if (name.size() < base.size() || name.compare(0, base.size(), base) != 0) continue;
			if (name.size() == base.size())
			{
				baseUsed = true;
				continue;
			}
			long long index = -1;
			if (NameBaseLength(name, index) == base.size() && index > highest) highest = index;
		}
		return highest;
	}
}


Scene::Scene() : Module()
{
	name = "scene";
}

Scene::~Scene()
{
}

bool Scene::Awake()
{
	LOG("[Scene] Inicializando módulo Scene...");
	return true;
}

bool Scene::Start()
{
	LOG("[Scene] Configurando escena por defecto...");
	isLoadingOrInitializing = true;

	// Cámara del editor (fuera de la jerarquía de la escena)
	editorCameraObj = std::make_unique<GameObject>("EditorCamera");
	auto camTrans = std::make_unique<TransformComponent>(editorCameraObj.get());
	camTrans->SetPosition(glm::vec4(0.0f, 1.0f, 5.0f, 1.0f));
	editorCameraObj->AddComponent(std::move(camTrans));

	auto camComp = std::make_unique<CameraComponent>(editorCameraObj.get());
	editorCameraObj->AddComponent(std::move(camComp));
	LOG("[Scene] Instanciada 'EditorCamera' interna en posición (0.0, 1.0, 5.0)");

	// Por requisito de entrega, al arrancar el motor se abre automáticamente la escena de la ciudad si existe
	constexpr const char* STARTUP_SCENE_PATH = "Assets/Scenes/Street.scene";
	if (FileSystem::Exists(STARTUP_SCENE_PATH) && Load(STARTUP_SCENE_PATH))
	{
		LOG("[Scene] Escena inicial '%s' cargada automáticamente (%zu entidades registradas)", STARTUP_SCENE_PATH, sceneEntities.size());
		return true;
	}

	// Respaldo: escena vacía con Main Camera si no existe Street.scene
	auto gameCamObj = std::make_unique<GameObject>("Main Camera");
	auto gameCamTrans = std::make_unique<TransformComponent>(gameCamObj.get());
	gameCamTrans->SetPosition(glm::vec3(0.0f, 2.0f, 7.0f));
	gameCamTrans->SetRotation(glm::vec3(-10.0f, 0.0f, 0.0f));
	gameCamObj->AddComponent(std::move(gameCamTrans));

	auto gameCamComp = std::make_unique<CameraComponent>(gameCamObj.get());
	gameCamObj->AddComponent(std::move(gameCamComp));

	gameCameraPtr = Register(std::move(gameCamObj), &sceneRoot);
	LOG("[Scene] Instanciada 'Main Camera' para la vista Game");



	RebuildSpacePartitioning();
	SetSelected(nullptr);

	currentScenePath.clear();
	sceneDirty = false;
	isLoadingOrInitializing = false;
	UpdateWindowTitle();

	LOG("[Scene] Escena inicial cargada con éxito (%zu entidades registradas)", sceneEntities.size());

	return true;
}

bool Scene::PreUpdate()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	ProcessPendingDestructions();
	ProcessPendingSceneChange();
	return true;
}

bool Scene::Update(float dt)
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	// Centralización del drag & drop de archivos
	if (Engine::GetInstance().input && Engine::GetInstance().input->HasDroppedFile())
	{
		std::string droppedPath = Engine::GetInstance().input->GetDroppedFilePath();
		HandleDroppedFile(droppedPath);
		Engine::GetInstance().input->ClearDroppedFile();
	}
	if (editorCameraObj)
	{
		editorCameraObj->Update(dt);
	}
	// Los GameObjects usan el tiempo de juego (0 fuera de Play); la cámara del editor, el real
	sceneRoot.Update(Engine::GetInstance().GetGameDt());
	ProcessPendingDestructions();

	if (spacePartitioningDirty)
	{
		RebuildSpacePartitioning();
	}
#ifdef _DEBUG
	TracyPlot("GameObjects", (int64_t)sceneEntities.size());
#endif
	return true;
}

bool Scene::PostUpdate()
{
#ifdef _DEBUG
	ZoneScoped;
#endif
	return true;
}

bool Scene::CleanUp()
{
	LOG("[Scene] Limpiando entidades de la escena (%zu entidades)...", sceneEntities.size());
	if (Engine::GetInstance().IsStopped())
	{
		SaveEditorState();
	}
	std::string().swap(playSnapshot); // clear() conservaría la capacidad: una escena entera
	pendingPlayRestore = false;
	octree.Clear();
	isLoadingOrInitializing = true;
	ClearScene();
	editorCameraObj.reset();
	return true;
}

void Scene::ClearScene()
{
	pendingDestruction.clear();
	selection.clear();
	selectionSet.clear();
	selected = nullptr;
	gameCameraPtr = nullptr;

	// Se desenganchan los hijos de la raíz antes de liberar la memoria, de una pasada: RemoveChild uno a uno era
	// O(hijos²) y cada deshacer, cargar o nueva escena pasa por aquí
	std::vector<GameObject*> rootChildren = sceneRoot.GetChildren();
	std::sort(rootChildren.begin(), rootChildren.end());
	sceneRoot.RemoveChildren(rootChildren);
	objectsByUID.clear();
	sceneEntities.clear();
}

std::string Scene::MakeUniqueName(const std::string& baseName) const
{
	// Mayor índice + 1 y no el primer hueco: así basta una pasada sin guardar los nombres usados
	bool baseUsed = false;
	const long long highest = FindHighestNameIndex(sceneEntities, baseName, baseUsed);
	if (!baseUsed) return baseName;
	return baseName + " (" + std::to_string(std::max(highest, 0LL) + 1) + ")";
}

std::string Scene::MakeDuplicateName(const std::string& sourceName) const
{
#ifdef _DEBUG
	ZoneScoped;
#endif
	// Se quita el sufijo del original: duplicar "Cube (1)" da "Cube (2)" y no "Cube (1) (1)", que crecía con cada Ctrl+D
	long long sourceIndex = -1;
	const std::string base = sourceName.substr(0, NameBaseLength(sourceName, sourceIndex));

	bool baseUsed = false;
	const long long highest = FindHighestNameIndex(sceneEntities, base, baseUsed);
	if (!baseUsed && highest < 0) return base;
	return base + " (" + std::to_string(std::max(highest, 0LL) + 1) + ")";
}

GameObject* Scene::Register(std::unique_ptr<GameObject> newObj, GameObject* parent)
{
	GameObject* ptr = newObj.get();
	GameObject* finalParent = (parent != nullptr && (parent == &sceneRoot || OwnsObject(parent))) ? parent : &sceneRoot;

	// Se conserva el transform local: un objeto nuevo o un nodo de modelo queda colocado respecto a su padre
	ptr->SetParent(finalParent, false);

	const uint64_t uid = (uint64_t)ptr->GetUUID();
	if (objectsByUID.find(uid) != objectsByUID.end())
	{
		LOG_WARNING("[Scene] UID %llu repetido al registrar '%s'", (unsigned long long)uid, ptr->GetName().c_str());
	}
	objectsByUID[uid] = ptr;
	sceneEntities.push_back(std::move(newObj));
	spacePartitioningDirty = true;
	if (!isLoadingOrInitializing)
	{
		MarkSceneDirty();
	}
	return ptr;
}

GameObject* Scene::CreateEmptyGameObject(GameObject* parent)
{
	std::string uniqueName = MakeUniqueName("GameObject");
	auto newObj = std::make_unique<GameObject>(uniqueName);

	auto newTrans = std::make_unique<TransformComponent>(newObj.get());
	newTrans->SetPosition(glm::vec3(0.0f, 0.0f, 0.0f));
	newObj->AddComponent(std::move(newTrans));

	GameObject* registered = Register(std::move(newObj), parent);
	LOG("[Scene] Empty GameObject '%s' creado (Total entidades: %zu)", uniqueName.c_str(), sceneEntities.size());
	return registered;
}

GameObject* Scene::CreatePrimitive(PrimitiveType type, GameObject* parent)
{
	std::string baseName = GeometryGenerator::GetName(type);
	std::string uniqueName = MakeUniqueName(baseName);
	auto newObj = std::make_unique<GameObject>(uniqueName);

	auto trans = std::make_unique<TransformComponent>(newObj.get());
	trans->SetPosition(glm::vec3(0.0f, 0.0f, 0.0f));
	newObj->AddComponent(std::move(trans));

	// Las primitivas son mallas internas del ResourceManager: todas las instancias comparten una
	newObj->AddComponent(std::make_unique<MeshComponent>(newObj.get(), ResourceManager::GetBuiltInMeshUID(type)));

	auto mat = std::make_unique<MaterialComponent>(newObj.get());
	mat->SetColor(glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));
	mat->SetUseTexture(false);
	newObj->AddComponent(std::move(mat));

	GameObject* registered = Register(std::move(newObj), parent);
	LOG("[Scene] Primitiva '%s' creada (Total entidades: %zu)", uniqueName.c_str(), sceneEntities.size());
	return registered;
}

GameObject* Scene::InstantiateModel(UID modelUID, GameObject* parent)
{
	ResourceManager* resources = Engine::GetInstance().resources.get();
	if (!resources) return nullptr;

	// El modelo solo se pide mientras se instancia; las mallas y texturas las piden los componentes
	Resource* resource = resources->RequestResource(modelUID);
	if (resource == nullptr || resource->GetType() != ResourceType::Model || !resource->IsLoaded())
	{
		if (resource) resources->ReleaseResource(modelUID);
		LOG_ERROR("[Scene] El modelo con UID %llu no existe o no se pudo cargar", (unsigned long long)modelUID);
		return nullptr;
	}

	const std::vector<ModelNode>& nodes = static_cast<const ResourceModel*>(resource)->GetNodes();
	std::vector<GameObject*> created(nodes.size(), nullptr);

	for (size_t i = 0; i < nodes.size(); ++i)
	{
		const ModelNode& node = nodes[i];
		auto go = std::make_unique<GameObject>(i == 0 ? MakeUniqueName(node.name) : node.name);

		auto transform = std::make_unique<TransformComponent>(go.get());
		transform->SetPosition(node.position);
		transform->SetRotation(node.rotation);
		transform->SetScale(node.scale);
		go->AddComponent(std::move(transform));

		if (node.mesh != INVALID_UID)
		{
			go->AddComponent(std::make_unique<MeshComponent>(go.get(), node.mesh));

			auto material = std::make_unique<MaterialComponent>(go.get());
			material->SetColor(node.color);
			material->SetTexture(node.texture);
			material->SetUseTexture(node.texture != INVALID_UID);
			go->AddComponent(std::move(material));
		}

		if (node.isCamera)
		{
			go->AddComponent(std::make_unique<CameraComponent>(go.get()));
		}

		// Los nodos vienen en preorden: el padre de 'i' ya se ha creado
		GameObject* nodeParent = (node.parent >= 0 && node.parent < static_cast<int>(i)) ? created[node.parent] : parent;
		created[i] = Register(std::move(go), nodeParent);
	}

	GameObject* root = created.empty() ? nullptr : created[0];
	if (root) LOG("[Scene] Modelo '%s' instanciado (%zu GameObjects)", resource->GetName().c_str(), created.size());

	resources->ReleaseResource(modelUID);
	spacePartitioningDirty = true;
	return root;
}

void Scene::OnResourcesRemoved(const std::vector<UID>& uids)
{
	if (uids.empty() || sceneEntities.empty()) return;

	const std::unordered_set<UID> removed(uids.begin(), uids.end());
	size_t affected = 0;
	for (const auto& entity : sceneEntities)
	{
		if (MeshComponent* mesh = entity->GetComponent<MeshComponent>())
		{
			if (mesh->GetMeshUID() != INVALID_UID && removed.count(mesh->GetMeshUID()) > 0)
			{
				mesh->MarkMeshMissing();
				++affected;
			}
		}
		if (MaterialComponent* material = entity->GetComponent<MaterialComponent>())
		{
			if (material->GetTextureUID() != INVALID_UID && removed.count(material->GetTextureUID()) > 0)
			{
				material->MarkTextureMissing();
				++affected;
			}
		}
	}

	if (affected > 0) LOG_WARNING("[Scene] %zu componente(s) usaban recursos borrados y se han quedado sin ellos", affected);
}

void Scene::DestroyGameObject(GameObject* target)
{
	PerfTimer timer;
	const size_t marked = MarkHierarchyForDestruction(target);
	if (marked == 0) return;

	// Desvinculación inmediata del padre superior (sin recalcular su transform: se va a liberar)
	if (target->GetParent()) target->GetParent()->RemoveChildren({ target });

	MarkSceneDirty();
	// La memoria sigue viva hasta ProcessPendingDestructions: el nombre aún se puede leer
	LOG("[Scene] GameObject '%.64s' y %zu descendiente(s) marcados para eliminación segura (%.2f ms)",
		target->GetName().c_str(), marked - 1, timer.ReadMs());
}

size_t Scene::MarkHierarchyForDestruction(GameObject* target)
{
	if (target == nullptr || target == &sceneRoot || !OwnsObject(target)) return 0;

	// El subárbol se encola directamente en pendingDestruction (sin pila aparte). No hace falta buscar repetidos:
	// lo encolado sale de objectsByUID al momento y OwnsObject lo rechaza si se vuelve a pedir
	const size_t first = pendingDestruction.size();
	pendingDestruction.push_back(target);
	for (size_t i = first; i < pendingDestruction.size(); ++i)
	{
		const std::vector<GameObject*>& children = pendingDestruction[i]->GetChildren();
		for (GameObject* child : children)
		{
			if (child) pendingDestruction.push_back(child);
		}
	}
	const size_t last = pendingDestruction.size();

	// Selección en lote: se quitan del conjunto y la lista se filtra una sola vez contra él
	if (!selectionSet.empty())
	{
		size_t removed = 0;
		for (size_t i = first; i < last; ++i) removed += selectionSet.erase(pendingDestruction[i]);
		if (removed > 0)
		{
			selection.erase(std::remove_if(selection.begin(), selection.end(),
				[this](GameObject* object) { return selectionSet.count(object) == 0; }), selection.end());
			if (selected != nullptr && selectionSet.count(selected) == 0) selected = selection.empty() ? nullptr : selection.back();
			selectionRevision++;
		}
	}

	for (size_t i = first; i < last; ++i)
	{
		GameObject* obj = pendingDestruction[i];
		// Si la cámara de juego estuviera en el subárbol, desvincularla para no dejar puntero colgante
		if (gameCameraPtr == obj) gameCameraPtr = nullptr;

		// Sale del mapa ya: deja de pertenecer a la escena aunque la memoria se libere en el siguiente frame
		const auto it = objectsByUID.find((uint64_t)obj->GetUUID());
		if (it != objectsByUID.end() && it->second == obj) objectsByUID.erase(it);
	}
	return last - first;
}

void Scene::ProcessPendingDestructions()
{
	if (pendingDestruction.empty()) return;

	std::unordered_set<GameObject*> destroySet(pendingDestruction.begin(), pendingDestruction.end());
	pendingDestruction.clear();

	// Desvincular relaciones padre-hijo internas antes de la destrucción de memoria
	for (GameObject* obj : destroySet)
	{
		if (obj->GetParent() && destroySet.find(obj->GetParent()) == destroySet.end())
		{
			obj->GetParent()->RemoveChild(obj);
		}
	}

	const size_t initialCount = sceneEntities.size();
	sceneEntities.erase(
		std::remove_if(sceneEntities.begin(), sceneEntities.end(), [&](const std::unique_ptr<GameObject>& ptr)
		{
			return destroySet.find(ptr.get()) != destroySet.end();
		}),
		sceneEntities.end()
	);

	LOG("[Scene] Liberados %zu GameObjects de la memoria de la escena (%zu restantes)",
		initialCount - sceneEntities.size(), sceneEntities.size());
	spacePartitioningDirty = true;
}

GameObject* Scene::DuplicateGameObject(GameObject* target, GameObject* parent)
{
	#ifdef _DEBUG
		ZoneScoped;
	#endif
	if (target == nullptr || !OwnsObject(target))
	{
		LOG_WARNING("[Scene] No se puede duplicar: GameObject nulo o no pertenece a la escena.");
		return nullptr;
	}

	PerfTimer timer;
	const size_t countBefore = sceneEntities.size();
	GameObject* duplicatedRoot = DuplicateHierarchy(target, parent);

	SetSelected(duplicatedRoot);
	if (duplicatedRoot)
	{
		LOG("[Scene] GameObject '%.64s' duplicado como '%.64s' (%zu GameObjects) en %.2f ms (Total entidades: %zu)",
			target->GetName().c_str(), duplicatedRoot->GetName().c_str(), sceneEntities.size() - countBefore,
			timer.ReadMs(), sceneEntities.size());
	}

	return duplicatedRoot;
}

GameObject* Scene::DuplicateHierarchy(GameObject* target, GameObject* parent)
{
#ifdef _DEBUG
	ZoneScoped;
#endif
	if (target == nullptr || !OwnsObject(target)) return nullptr;

	GameObject* targetParent = (parent != nullptr) ? parent : target->GetParent();
	if (targetParent == nullptr)
	{
		targetParent = &sceneRoot;
	}

	struct DuplicateTask
	{
		GameObject* src;
		GameObject* parentNode;
	};

	std::vector<DuplicateTask> stack;
	stack.push_back({ target, targetParent });
	GameObject* duplicatedRoot = nullptr;

	while (!stack.empty())
	{
		DuplicateTask current = stack.back();
		stack.pop_back();

		GameObject* src = current.src;
		GameObject* parentNode = current.parentNode;
		if (!src) continue;

		// El clon copia el transform local y Register lo conserva bajo su nuevo padre; solo la raíz recibe sufijo (1), (2)...
		std::unique_ptr<GameObject> clone = src->Duplicate();
		if (duplicatedRoot == nullptr)
		{
			clone->SetName(MakeDuplicateName(src->GetName()));
		}
		GameObject* registeredClone = Register(std::move(clone), parentNode);

		if (duplicatedRoot == nullptr)
		{
			duplicatedRoot = registeredClone;
		}

		const std::vector<GameObject*>& children = src->GetChildren();
		for (size_t i = children.size(); i > 0; --i)
		{
			stack.push_back({ children[i - 1], registeredClone });
		}
	}

	return duplicatedRoot;
}

void Scene::HandleDroppedFile(const std::string& filePath)
{
	ImporterManager::HandleDroppedFile(filePath, selected);
	spacePartitioningDirty = true;
}

void Scene::SetTreeParameters(int maxObjectsPerNode, int maxDepth)
{
	maxObjectsPerNode = std::max(1, maxObjectsPerNode);
	maxDepth = std::max(1, maxDepth);
	if (treeMaxObjectsPerNode != maxObjectsPerNode || treeMaxDepth != maxDepth)
	{
		treeMaxObjectsPerNode = maxObjectsPerNode;
		treeMaxDepth = maxDepth;
		RebuildSpacePartitioning();
		MarkSceneDirty();
	}
}

void Scene::MarkSpacePartitioningDirty(const GameObject* moved)
{
	if (moved == nullptr) { spacePartitioningDirty = true; return; }
	std::stack<const GameObject*> stack;
	stack.push(moved);
	while (!stack.empty())
	{
		const GameObject* node = stack.top();
		stack.pop();
		if (node->IsStatic())
		{
			spacePartitioningDirty = true;
			return;
		}
		for (const GameObject* child : node->GetChildren()) stack.push(child);
	}
}

void Scene::RebuildSpacePartitioning()
{
	std::vector<Octree::Entry> staticEntries;

	std::stack<GameObject*> stack;
	stack.push(&sceneRoot);

	while (!stack.empty())
	{
		GameObject* node = stack.top();
		stack.pop();
		if (!node || !node->IsActive()) continue;

		if (node != &sceneRoot && node->IsStatic() && node->HasWorldAABB())
		{
			staticEntries.push_back({ node, node->GetWorldAABB() });
		}

		const std::vector<GameObject*>& children = node->GetChildren();
		for (size_t i = children.size(); i > 0; --i)
		{
			stack.push(children[i - 1]);
		}
	}

	octree.Build(staticEntries, treeMaxObjectsPerNode, treeMaxDepth);
	spacePartitioningDirty = false;

	// Mover un Static reconstruye cada frame: solo se avisa cuando cambia el árbol
	if (staticEntries.size() != loggedOctreeObjects || octree.GetNodeCount() != loggedOctreeNodes)
	{
		loggedOctreeObjects = staticEntries.size();
		loggedOctreeNodes = octree.GetNodeCount();
		LOG("[Scene] Space Partitioning reconstruido (%zu objetos Static): Octree=%zu nodos, profundidad %d",
			staticEntries.size(), octree.GetNodeCount(), octree.GetDepthReached());
	}
}

std::string Scene::GetSceneDisplayName() const
{
	if (currentScenePath.empty())
	{
		return "Untitled";
	}
	std::filesystem::path p(currentScenePath);
	std::string stem = p.stem().string();
	return stem.empty() ? "Untitled" : stem;
}

void Scene::MarkSceneDirty()
{
	if (isLoadingOrInitializing) return;
	if (!sceneDirty)
	{
		sceneDirty = true;
		UpdateWindowTitle();
	}
}

void Scene::UpdateWindowTitle() const
{
	if (Engine::GetInstance().window)
	{
		std::string suffix = " - " + GetSceneDisplayName();
		if (sceneDirty)
		{
			suffix += "*";
		}
		Engine::GetInstance().window->SetSceneTitleInfo(suffix);
	}
}

void Scene::NewScene()
{
	if (Engine::GetInstance().IsStopped())
	{
		SaveEditorState();
	}
	isLoadingOrInitializing = true;
	ClearScene();
	++sceneLoadVersion;

	if (CameraComponent* editorCam = editorCameraObj ? editorCameraObj->GetComponent<CameraComponent>() : nullptr)
	{
		editorCam->ResetCamera();
	}

	// Instanciar Main Camera por defecto en la nueva escena
	auto gameCamObj = std::make_unique<GameObject>("Main Camera");
	auto gameCamTrans = std::make_unique<TransformComponent>(gameCamObj.get());
	gameCamTrans->SetPosition(glm::vec3(0.0f, 2.0f, 7.0f));
	gameCamTrans->SetRotation(glm::vec3(-10.0f, 0.0f, 0.0f));
	gameCamObj->AddComponent(std::move(gameCamTrans));

	auto gameCamComp = std::make_unique<CameraComponent>(gameCamObj.get());
	gameCamObj->AddComponent(std::move(gameCamComp));

	gameCameraPtr = Register(std::move(gameCamObj), &sceneRoot);
	selectionRevision++;
	RebuildSpacePartitioning();

	currentScenePath.clear();
	sceneDirty = false;
	isLoadingOrInitializing = false;
	UpdateWindowTitle();

	LOG("[Scene] Nueva escena creada ('Untitled', 1 entidad: 'Main Camera').");
}

GameObject* Scene::CreateCamera(GameObject* parent)
{
	auto newObj = std::make_unique<GameObject>(MakeUniqueName("Camera"));
	newObj->AddComponent(std::make_unique<TransformComponent>(newObj.get()));
	auto camera = std::make_unique<CameraComponent>(newObj.get());

	// Cada cámara nueva va al primer display libre, para poder verla en la vista Game eligiendo ese display
	bool used[CameraComponent::MAX_DISPLAYS] = {};
	for (const GameObject* other : GetCameras())
	{
		used[other->GetComponent<CameraComponent>()->targetDisplay] = true;
	}
	for (int display = 0; display < CameraComponent::MAX_DISPLAYS; ++display)
	{
		if (!used[display])
		{
			camera->targetDisplay = display;
			break;
		}
	}
	newObj->AddComponent(std::move(camera));

	GameObject* registered = Register(std::move(newObj), parent);
	if (gameCameraPtr == nullptr) SetGameCamera(registered); // la primera de la escena es la Main Camera
	LOG("[Scene] Cámara '%s' creada (Display %d)", registered->GetName().c_str(),
		registered->GetComponent<CameraComponent>()->targetDisplay + 1);
	return registered;
}

void Scene::SetGameCamera(GameObject* cameraObject)
{
	if (cameraObject == nullptr || (OwnsObject(cameraObject) && cameraObject->GetComponent<CameraComponent>() != nullptr))
	{
		gameCameraPtr = cameraObject;
		MarkSceneDirty();
	}
}
