#pragma once

#include "../Module.h"
#include "GameObjects/GameObject.h"
#include "../Render/Primitives/GeometryGenerator.h"
#include "Octree.h"
#include "../ResourceManagement/Resource.h"
#include <vector>
#include <memory>
#include <string>
#include <array>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

// Coste del último picking con el ratón (se muestra en el editor)
struct PickStats
{
	int candidates = 0;      // objetos cuya AABB atraviesa el rayo
	int meshesTested = 0;    // objetos a los que se les han probado los triángulos
	int trianglesTested = 0;
	int nodesVisited = 0;    // nodos del Octree
	double milliseconds = 0.0;
};

class Scene : public Module
{
public:
	Scene();
	virtual ~Scene();

	bool Awake() override;
	bool Start() override;
	bool PreUpdate() override;
	bool Update(float dt) override;
	bool PostUpdate() override;
	bool CleanUp() override;

	// Creación de GameObjects con soporte para padre opcional (nullptr = cuelga de sceneRoot)
	GameObject* CreateEmptyGameObject(GameObject* parent = nullptr);
	GameObject* CreatePrimitive(PrimitiveType type, GameObject* parent = nullptr);
	// Cámara de juego en el primer display libre; si la escena no tiene Main Camera, pasa a serlo
	GameObject* CreateCamera(GameObject* parent = nullptr);
	// Crea un GameObject por nodo de un modelo importado (ResourceModel)
	GameObject* InstantiateModel(UID modelUID, GameObject* parent = nullptr);
	// El ResourceManager avisa de que estos recursos se han borrado: los componentes los sueltan
	void OnResourcesRemoved(const std::vector<UID>& uids);
	GameObject* DuplicateGameObject(GameObject* target, GameObject* parent = nullptr);

	// Destrucción recursiva en cascada y segura de GameObjects
	void DestroyGameObject(GameObject* target);

	// Archivo soltado en la ventana: modelo => importa, textura => se asigna al seleccionado
	void HandleDroppedFile(const std::string& filePath);

	GameObject* GetRoot() { return &sceneRoot; }
	const GameObject* GetRoot() const { return &sceneRoot; }
	// Cámara del editor (fuera de la jerarquía) y cámara de juego ("Main Camera" en el .scene)
	GameObject* GetEditorCameraObject() const { return editorCameraObj.get(); }
	GameObject* GetGameCameraObject() const { return gameCameraPtr; }
	void SetGameCamera(GameObject* cameraObject); // solo un objeto de la escena con cámara (o nullptr)
	std::vector<GameObject*> GetCameras() const;  // las de juego, en el orden de la Hierarchy
	// La que se ve en un display de la vista Game: la Main Camera si apunta a él; si no, la primera que lo haga
	GameObject* GetCameraForDisplay(int display) const;

	// Selección múltiple. El activo (el último seleccionado) es el que usan Inspector, cámara y drag & drop.
	// El root y objetos que no pertenezcan a la escena se rechazan.
	void SetSelected(GameObject* object) { Select(object); }
	GameObject* GetSelected() const { return selected; }
	const std::vector<GameObject*>& GetSelection() const { return selection; }
	bool HasSelection() const { return !selection.empty(); }
	bool IsSelected(const GameObject* object) const { return selectionSet.count(object) > 0; }
	// Seleccionado o descendiente de un seleccionado (contorno del render)
	bool IsInSelectedHierarchy(const GameObject* object) const;
	void Select(GameObject* object);               // sustituye la selección (nullptr = ninguna)
	void AddToSelection(GameObject* object);       // la amplía y lo hace activo
	void RemoveFromSelection(GameObject* object);
	void ToggleSelection(GameObject* object);      // Ctrl + clic
	void SetSelection(const std::vector<GameObject*>& objects, GameObject* active = nullptr);
	void ClearSelection() { Select(nullptr); }
	void SelectAll();
	// Sin los que ya cuelgan de otro seleccionado: es lo que se duplica, borra o mueve
	std::vector<GameObject*> GetTopLevelSelection() const;
	std::vector<uint64_t> GetSelectionUIDs() const;
	void SelectByUIDs(const std::vector<uint64_t>& uids, uint64_t activeUID = 0);
	// Duplica o borra la selección de nivel superior; tras duplicar quedan seleccionadas las copias
	std::vector<GameObject*> DuplicateSelection();
	void DestroySelection();
	uint64_t GetSelectionRevision() const { return selectionRevision; }
	void NotifySelectionHierarchyChanged() { selectionRevision++; }

	// Comprueba si un puntero a GameObject es propiedad viva de esta escena (O(1) por el mapa de UID)
	bool OwnsObject(const GameObject* object) const;
	GameObject* FindByUID(uint64_t uid) const;

	// baseName si está libre; si no, baseName + " (n)" con n = mayor índice usado + 1
	std::string MakeUniqueName(const std::string& baseName) const;
	// Nombre de una copia, como Unity: "Cube" o "Cube (2)" -> "Cube (n)" con n = mayor índice usado + 1 (sin encadenar sufijos)
	std::string MakeDuplicateName(const std::string& sourceName) const;
	GameObject* Register(std::unique_ptr<GameObject> newObj, GameObject* parent = nullptr);

	// Space Partitioning (Octree para objetos Static)
	void MarkSpacePartitioningDirty() { spacePartitioningDirty = true; }
	// Tras mover un objeto: solo hace falta reconstruir si él o algún descendiente es Static
	void MarkSpacePartitioningDirty(const GameObject* moved);
	void RebuildSpacePartitioning();
	const Octree& GetOctree() const { return octree; }
	// Sin Octree, los Static se prueban uno a uno como los demás (para comparar)
	bool IsUsingOctree() const { return useOctree; }
	void SetUseOctree(bool enabled) { useOctree = enabled; }

	int GetTreeMaxObjects() const { return treeMaxObjectsPerNode; }
	int GetTreeMaxDepth() const { return treeMaxDepth; }
	void SetTreeParameters(int maxObjectsPerNode, int maxDepth);

	// Consultas del render y del picking (SceneQueries.cpp). Solo objetos activos con malla.
	void CollectRenderables(std::vector<GameObject*>& outObjects) const;
	// Los que no quedan fuera del frustum; los Static, con el Octree si está al día
	void CollectVisible(const Frustum& frustum, std::vector<GameObject*>& outObjects, CullingStats* stats = nullptr) const;
	// El más cercano cuyos triángulos atraviesa el rayo hasta maxDistance (nullptr si ninguno). Guarda el rayo y el coste
	GameObject* PickObject(const Ray& ray, float maxDistance, float* outDistance = nullptr);
	const PickStats& GetLastPickStats() const { return lastPickStats; }
	bool HasLastPickRay() const { return hasLastPickRay; }
	const Ray& GetLastPickRay() const { return lastPickRay; }
	float GetLastPickRayLength() const { return lastPickRayLength; }

	// Serialización de Escena: Save(file) y Load(file) en formato JSON + Custom File Format (.mesh)
	bool Save(const std::string& filePath) const;
	bool Load(const std::string& filePath);
	void NewScene();

	// Cambios de escena pedidos durante el frame: se hacen al principio del siguiente (PreUpdate), cuando
	// nadie tiene punteros a GameObjects a medio usar. El editor usa estos y no Load / NewScene directamente.
	// Pedir otra escena saca del Play: la restauración de Stop se descarta, salvo que la carga falle.
	void RequestLoadScene(const std::string& filePath);
	void RequestNewScene();
	bool HasPendingSceneChange() const { return pendingSceneChange != PendingSceneChange::None || pendingPlayRestore || pendingUndoRestore; }
	// Cambia al sustituir la escena entera (cargar, nueva, Stop): el historial de Undo deja de servir
	uint64_t GetSceneLoadVersion() const { return sceneLoadVersion; }

	// Undo del editor: escena en JSON compacto y su restauración al principio del siguiente frame, con la
	// selección dada (la cámara del editor no se mueve)
	std::string SerializeToString() const;
	void RequestRestoreSnapshot(const std::string& text, const std::vector<uint64_t>& selectionUIDs, uint64_t activeUID);

	const std::string& GetCurrentScenePath() const { return currentScenePath; }
	bool HasSavedScenePath() const { return !currentScenePath.empty(); }
	std::string GetSceneDisplayName() const;

	bool IsSceneDirty() const { return sceneDirty; }
	void MarkSceneDirty();
	void UpdateWindowTitle() const;

	// Copia en memoria de la escena al pulsar Play; Stop la restaura al principio del siguiente frame
	bool SavePlaySnapshot();
	void RequestRestorePlaySnapshot();
	size_t GetPlaySnapshotSize() const { return playSnapshot.size(); }

private:

	void ProcessPendingDestructions();
	// Copia 'target' y su jerarquía sin LOG ni tocar la selección (lo hacen DuplicateGameObject y DuplicateSelection)
	GameObject* DuplicateHierarchy(GameObject* target, GameObject* parent);
	// Encola 'target' y su jerarquía para destruirlos sin soltarlo de su padre; devuelve cuántos (0 si no es de la escena)
	size_t MarkHierarchyForDestruction(GameObject* target);
	void ProcessPendingSceneChange();
	void RestorePlaySnapshot();
	void RestoreUndoSnapshot();
	// Escena <-> JSON sin tocar ficheros. editorState: cámara del editor y selección guardadas (vacío = la cámara no cambia)
	nlohmann::json SerializeToJson(const std::string& sceneName) const;
	bool LoadFromJson(const nlohmann::json& root, const std::string& sourceName, const nlohmann::json& editorState);
	void SaveEditorState() const;
	// Vacía la escena (sin cámara del editor ni árboles); la usan cargar, nueva escena y CleanUp
	void ClearScene();

	enum class PendingSceneChange { None, Load, New };
	PendingSceneChange pendingSceneChange = PendingSceneChange::None;
	std::string pendingScenePath;
	std::string playSnapshot;        // escena en JSON al pulsar Play (vacía fuera del Play)
	bool pendingPlayRestore = false; // Stop pendiente de restaurarla
	bool prePlaySceneDirty = false;
	uint64_t sceneLoadVersion = 0;
	std::string pendingUndoText;     // copia del Undo pendiente de restaurar
	std::vector<uint64_t> pendingUndoSelection;
	uint64_t pendingUndoActive = 0;
	bool pendingUndoRestore = false;

	GameObject sceneRoot;
	std::vector<std::unique_ptr<GameObject>> sceneEntities;
	std::unordered_map<uint64_t, GameObject*> objectsByUID; // solo objetos vivos (no encolados para destruir)
	std::vector<GameObject*> pendingDestruction;

	Octree octree;
	bool spacePartitioningDirty = true;
	size_t loggedOctreeObjects = SIZE_MAX, loggedOctreeNodes = SIZE_MAX; // solo se avisa si cambia el árbol
	bool useOctree = true;
	int treeMaxObjectsPerNode = 1;
	int treeMaxDepth = 5;
	mutable std::vector<GameObject*> treeVisible; // resultado del árbol en CollectVisible (se reutiliza entre frames)

	PickStats lastPickStats;
	Ray lastPickRay;
	float lastPickRayLength = 0.0f;
	bool hasLastPickRay = false;

	std::unique_ptr<GameObject> editorCameraObj;
	GameObject* gameCameraPtr = nullptr;
	GameObject* selected = nullptr;                          // objeto activo de la selección
	std::vector<GameObject*> selection;                      // en el orden en que se seleccionaron
	std::unordered_set<const GameObject*> selectionSet;      // IsSelected en O(1): el render lo consulta por objeto
	uint64_t selectionRevision = 0;
	mutable std::string currentScenePath;
	mutable bool sceneDirty = false;
	mutable bool isLoadingOrInitializing = false;
};
