#pragma once
#include "Component.h"
#include "TransformComponent.h"
#include "../../../Geometry/AABB.h"
#include "../../../Geometry/Frustum.h"
#include "../../../Geometry/Ray.h"
#include <glm/vec3.hpp>
#include <glm/mat4x4.hpp>
#include <memory>

class GameObject;

// Cámara en perspectiva u ortográfica. Dos usos:
// - Cámara del editor (fuera de la jerarquía), como la vista Scene de Unity: un pivote, la distancia a él y
//   yaw/pitch; la posición sale de ahí. Clic derecho: mirar y volar (WASD/QE, Shift, la rueda cambia la
//   velocidad). Alt + clic izquierdo: orbitar el pivote. Clic central: pan. Alt + clic derecho o rueda: zoom.
//   F: encuadra la selección (animado).
// - Cámaras de juego: su vista sale del TransformComponent (se editan en el Inspector).
class CameraComponent : public Component
{
public:
    CameraComponent(GameObject* owner);
    ~CameraComponent() override = default;

    std::unique_ptr<Component> Clone(GameObject* newOwner) const override;

    void Save(nlohmann::json& out) const override;
    void Load(const nlohmann::json& in) override;
    // Cámara del editor: pivote, distancia, orientación y ajustes (van en Library/EditorState, no en el .scene)
    void SaveEditorView(nlohmann::json& out) const;
    void LoadEditorView(const nlohmann::json& in);

    void Update(float dt) override;

    glm::mat4 GetViewMatrix() const;
    glm::mat4 GetProjectionMatrix(float aspectRatio) const;
    Frustum GetFrustum(float aspectRatio) const;
    glm::vec3 GetWorldPosition() const;

    // Rayo por el píxel (mouseX, mouseY) de un viewport de width x height (vale también en ortográfica).
    // Empieza en el plano cercano; outLength = distancia hasta el lejano
    Ray ScreenPointToRay(float mouseX, float mouseY, float width, float height, float* outLength = nullptr) const;
    // Objeto más cercano bajo el píxel; no cambia la selección
    GameObject* PickAt(float mouseX, float mouseY, float width, float height);

    void FocusOnObject(GameObject* target); // encuadra (animado) el objeto y sus hijos
    void FrameBounds(const AABB& bounds);   // encuadra (animado) una caja
    void FrameBoundsInstant(const AABB& bounds, float viewYaw = -135.0f, float viewPitch = -30.0f); // encuadre inmediato al abrir escena
    void FrameSelection();                  // encuadra la selección con sus hijos (tecla F, doble clic)
    void ResetCamera();
    void AlignViewToAxis(const glm::vec3& axisSide); // la cámara pasa (animada) a ese lado del pivote

    // El Editor informa si el ratón está sobre el viewport de Scene para filtrar el input de cámara
    void SetViewportHovered(bool hovered) { viewportHovered = hovered; }
    bool IsViewportHovered() const { return viewportHovered; }
    bool IsControllingCamera() const { return navMode != NavMode::None; }
    enum class NavMode { None, Fly, Orbit, Pan, Zoom };
    NavMode GetNavMode() const { return navMode; } // el editor cambia el cursor según la navegación
    // Herramienta Vista (Hand) del editor: el clic izquierdo hace pan
    void SetHandToolActive(bool active) { handToolActive = active; }
    // Estado del gizmo del editor en este frame: con el ratón encima o arrastrándolo, la cámara no empieza a navegar
    void SetGizmoState(bool hovered, bool inUse) { gizmoHovered = hovered; gizmoInUse = inUse; }

    float fov = 45.0f;
    float nearPlane = 0.1f;
    float farPlane = 500.0f;

    // Cámaras de juego
    bool frustumCulling = true; // la vista Game descarta lo que queda fuera de su frustum
    float orthoSize = 5.0f;     // mitad del alto visible en ortográfica
    int targetDisplay = 0;      // display de la vista Game en el que se ve (0 = Display 1), como en Unity
    static constexpr int MAX_DISPLAYS = 8;

    // Perspectiva u ortográfica (en la del editor, el alto visible sale de la distancia al pivote)
    bool IsOrthographic() const { return orthographic; }
    void SetOrthographic(bool ortho) { orthographic = ortho; }

    float GetMovementSpeed() const { return movementSpeed; }
    void SetMovementSpeed(float speed);
    float GetSpeedOverlayTime() const { return speedOverlayTime; } // segundos que le quedan al aviso de velocidad

    float GetMouseSensitivity() const { return mouseSensitivity; }
    void SetMouseSensitivity(float sens) { mouseSensitivity = sens; }

    float GetOrbitDistance() const { return distance; }
    void SetOrbitDistance(float dist);
    const glm::vec3& GetPivot() const { return pivot; }
    void SetPivot(const glm::vec3& newPivot);
    const glm::vec3& GetFront() const { return front; }
    const glm::vec3& GetRight() const { return right; }
    const glm::vec3& GetUp() const { return up; }
    glm::vec3 GetEyePosition() const { return pivot - front * distance; }
    float GetPivotDistance() const { return distance; }
    // Lleva (animada) la cámara a 'eye' mirando a 'target', que pasa a ser el pivote
    void LookAtFrom(const glm::vec3& eye, const glm::vec3& target);

private:

    bool IsEditorCamera() const;
    void UpdateCameraVectors();
    void SyncTransform(); // posición del Transform = pivote - delante * distancia
    void UpdateAnimation(float dtSeconds);
    void AnimateTo(const glm::vec3& newPivot, float newDistance, float newYaw, float newPitch);
    float GetHalfHeightAtPivot() const;

    TransformComponent* transform = nullptr;
    bool viewportHovered = false;
    bool gizmoHovered = false;
    bool gizmoInUse = false;
    bool handToolActive = false;
    bool orthographic = false;

    NavMode navMode = NavMode::None;
    int navButton = 0; // botón del ratón que mantiene la navegación actual
    bool wasRelativeMouseMode = false;
    float lockedMouseX = 0.0f;
    float lockedMouseY = 0.0f;
    float flyTime = 0.0f; // segundos moviéndose con WASD (aceleración)
    float speedOverlayTime = 0.0f;

    glm::vec3 front = glm::vec3(0.0f, 0.0f, -1.0f);
    glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 right = glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 worldUp = glm::vec3(0.0f, 1.0f, 0.0f);

    float yaw = -90.0f;
    float pitch = 0.0f;
    glm::vec3 pivot = glm::vec3(0.0f);
    float distance = 5.0f;

    // Transiciones animadas (encuadrar, alinear a un eje)
    bool animating = false;
    glm::vec3 targetPivot = glm::vec3(0.0f);
    float targetDistance = 5.0f;
    float targetYaw = -90.0f;
    float targetPitch = 0.0f;

    float movementSpeed = 5.0f;
    float mouseSensitivity = 0.1f;
};
