#include "CameraComponent.h"
#include "../../../Engine.h"
#include "../../../Input/Input.h"
#include "../../../Window/Window.h"
#include "../GameObject.h"
#include "../../Scene.h"
#include "../../../../Utils/JsonHelpers.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace
{
    constexpr float PITCH_LIMIT = 89.9f;
    constexpr float MIN_DISTANCE = 0.01f;
    constexpr float MAX_DISTANCE = 100000.0f;
    constexpr float MIN_FLY_SPEED = 0.05f;
    constexpr float MAX_FLY_SPEED = 500.0f;

    // Diferencia de ángulos (grados) por el camino más corto: -180..180
    float ShortestAngle(float from, float to)
    {
        float delta = std::fmod(to - from, 360.0f);
        if (delta > 180.0f) delta -= 360.0f;
        if (delta < -180.0f) delta += 360.0f;
        return delta;
    }

    // Caja a encuadrar: el objeto y sus hijos; sin malla, un cubo de 2 m en su posición
    AABB FocusBounds(const GameObject& target)
    {
        AABB bounds = target.GetHierarchyAABB();
        if (!bounds.IsValid())
        {
            const glm::vec3 position = glm::vec3(target.GetWorldMatrix()[3]);
            bounds = AABB(position - glm::vec3(1.0f), position + glm::vec3(1.0f));
        }
        return bounds;
    }
}

CameraComponent::CameraComponent(GameObject* owner) : Component(COMPONENT_CAMERA, owner)
{
    transform = owner ? owner->GetComponent<TransformComponent>() : nullptr;
    UpdateCameraVectors();
    if (transform) pivot = transform->GetPosition() + front * distance;
}

std::unique_ptr<Component> CameraComponent::Clone(GameObject* newOwner) const
{
    auto clone = std::make_unique<CameraComponent>(newOwner);
    clone->fov = this->fov;
    clone->nearPlane = this->nearPlane;
    clone->farPlane = this->farPlane;
    clone->orthographic = this->orthographic;
    clone->frustumCulling = this->frustumCulling;
    clone->orthoSize = this->orthoSize;
    clone->targetDisplay = this->targetDisplay;
    clone->movementSpeed = this->movementSpeed;
    clone->mouseSensitivity = this->mouseSensitivity;
    clone->distance = this->distance;
    clone->pivot = this->pivot;
    clone->yaw = this->yaw;
    clone->pitch = this->pitch;
    clone->UpdateCameraVectors();
    if (!active) clone->Disable();
    return clone;
}

void CameraComponent::Save(nlohmann::json& out) const
{
    out["active"] = active;
    out["fov"] = fov;
    out["near"] = nearPlane;
    out["far"] = farPlane;
    out["frustumCulling"] = frustumCulling;
    out["orthographic"] = orthographic;
    out["orthoSize"] = orthoSize;
    out["targetDisplay"] = targetDisplay;
}

void CameraComponent::Load(const nlohmann::json& in)
{
    active = JsonHelpers::Get(in, "active", true);
    JsonHelpers::Read(in, "fov", fov);
    JsonHelpers::Read(in, "near", nearPlane);
    JsonHelpers::Read(in, "far", farPlane);
    JsonHelpers::Read(in, "frustumCulling", frustumCulling);
    JsonHelpers::Read(in, "orthographic", orthographic);
    JsonHelpers::Read(in, "orthoSize", orthoSize);
    JsonHelpers::Read(in, "targetDisplay", targetDisplay);
    fov = std::clamp(fov, 1.0f, 179.0f);
    nearPlane = std::max(nearPlane, 0.001f);
    farPlane = std::max(farPlane, nearPlane + 0.01f);
    orthoSize = std::max(orthoSize, 0.001f);
    targetDisplay = std::clamp(targetDisplay, 0, MAX_DISPLAYS - 1);
    transform = owner ? owner->GetComponent<TransformComponent>() : nullptr;
}

void CameraComponent::SaveEditorView(nlohmann::json& out) const
{
    out["pivot"] = JsonHelpers::FromVec3(pivot);
    out["distance"] = distance;
    out["yaw"] = yaw;
    out["pitch"] = pitch;
    out["orthographic"] = orthographic;
    out["fov"] = fov;
    out["near"] = nearPlane;
    out["far"] = farPlane;
    out["movementSpeed"] = movementSpeed;
    out["mouseSensitivity"] = mouseSensitivity;
}

void CameraComponent::LoadEditorView(const nlohmann::json& in)
{
    JsonHelpers::ReadVec3(in, "pivot", pivot);
    JsonHelpers::Read(in, "distance", distance);
    JsonHelpers::Read(in, "yaw", yaw);
    JsonHelpers::Read(in, "pitch", pitch);
    JsonHelpers::Read(in, "orthographic", orthographic);
    JsonHelpers::Read(in, "fov", fov);
    JsonHelpers::Read(in, "near", nearPlane);
    JsonHelpers::Read(in, "far", farPlane);
    JsonHelpers::Read(in, "movementSpeed", movementSpeed);
    JsonHelpers::Read(in, "mouseSensitivity", mouseSensitivity);

    distance = std::clamp(distance, MIN_DISTANCE, MAX_DISTANCE);
    pitch = std::clamp(pitch, -PITCH_LIMIT, PITCH_LIMIT);
    fov = std::clamp(fov, 1.0f, 179.0f);
    nearPlane = std::max(nearPlane, 0.001f);
    farPlane = std::max(farPlane, nearPlane + 0.01f);
    movementSpeed = std::clamp(movementSpeed, MIN_FLY_SPEED, MAX_FLY_SPEED);
    animating = false;
    UpdateCameraVectors();
    SyncTransform();
}

bool CameraComponent::IsEditorCamera() const
{
    const Scene* scene = Engine::GetInstance().scene.get();
    return scene != nullptr && owner == scene->GetEditorCameraObject();
}

float CameraComponent::GetHalfHeightAtPivot() const
{
    return distance * std::tan(glm::radians(std::clamp(fov, 1.0f, 179.0f)) * 0.5f);
}

void CameraComponent::Update(float dt)
{
    if (!transform && owner) transform = owner->GetComponent<TransformComponent>();
    if (!transform || !IsEditorCamera()) return; // solo la cámara del editor se controla con ratón y teclado

    const float dtSeconds = dt / 1000.0f;
    Input* input = Engine::GetInstance().input.get();
    SDL_Window* sdlWindow = Engine::GetInstance().window->GetWindow();
    if (speedOverlayTime > 0.0f) speedOverlayTime = std::max(0.0f, speedOverlayTime - dtSeconds);

    if (input->GetWindowEvent(WE_HIDE)) // sin foco: se suelta el ratón
    {
        if (wasRelativeMouseMode)
        {
            SDL_SetWindowRelativeMouseMode(sdlWindow, false);
            wasRelativeMouseMode = false;
        }
        navMode = NavMode::None;
        return;
    }

    const bool alt = input->IsAlt();
    const bool shift = input->IsShift();

    // Una navegación solo empieza si el clic empieza dentro de la vista Scene; acaba al soltar ese botón
    if (navMode == NavMode::None && viewportHovered && !gizmoInUse)
    {
        if (input->IsMouseDown(SDL_BUTTON_RIGHT))
        {
            navMode = alt ? NavMode::Zoom : NavMode::Fly;
            navButton = SDL_BUTTON_RIGHT;
        }
        else if (input->IsMouseDown(SDL_BUTTON_MIDDLE)) // con o sin Alt
        {
            navMode = NavMode::Pan;
            navButton = SDL_BUTTON_MIDDLE;
        }
        else if (input->IsMouseDown(SDL_BUTTON_LEFT) && !gizmoHovered && (alt || handToolActive)) // haya o no selección
        {
            navMode = alt ? NavMode::Orbit : NavMode::Pan;
            navButton = SDL_BUTTON_LEFT;
        }

        if (navMode != NavMode::None)
        {
            animating = false;
            flyTime = 0.0f;
        }
    }
    if (navMode != NavMode::None && !input->IsMouseHeld(navButton)) navMode = NavMode::None;

    // Mientras se navega, el ratón se oculta y queda fijo; al soltar vuelve a donde estaba
    const bool activeControl = (navMode != NavMode::None);
    if (activeControl && !wasRelativeMouseMode)
    {
        SDL_GetMouseState(&lockedMouseX, &lockedMouseY);
        SDL_CaptureMouse(false);
        SDL_SetWindowRelativeMouseMode(sdlWindow, true);
        wasRelativeMouseMode = true;
    }
    else if (!activeControl && wasRelativeMouseMode)
    {
        SDL_SetWindowRelativeMouseMode(sdlWindow, false);
        SDL_WarpMouseInWindow(sdlWindow, lockedMouseX, lockedMouseY);
        wasRelativeMouseMode = false;
    }

    const glm::vec2 mouseDelta = activeControl ? input->GetMouseDelta() : glm::vec2(0.0f);
    const float scroll = input->GetMouseScrollDelta();

    switch (navMode)
    {
    case NavMode::Fly:
    {
        // Mirar alrededor girando sobre la posición de la cámara (el pivote se mueve con ella)
        const glm::vec3 eye = pivot - front * distance;
        yaw += mouseDelta.x * mouseSensitivity;
        pitch = std::clamp(pitch - mouseDelta.y * mouseSensitivity, -PITCH_LIMIT, PITCH_LIMIT);
        UpdateCameraVectors();

        glm::vec3 move(0.0f);
        if (input->IsKeyHeld(SDL_SCANCODE_W)) move += front;
        if (input->IsKeyHeld(SDL_SCANCODE_S)) move -= front;
        if (input->IsKeyHeld(SDL_SCANCODE_D)) move += right;
        if (input->IsKeyHeld(SDL_SCANCODE_A)) move -= right;
        if (input->IsKeyHeld(SDL_SCANCODE_E)) move += worldUp;
        if (input->IsKeyHeld(SDL_SCANCODE_Q)) move -= worldUp;

        glm::vec3 newEye = eye;
        if (glm::length(move) > 0.0f)
        {
            // Cuanto más tiempo se mantiene la tecla, más rápido (hasta x2,5); Shift x2
            flyTime += dtSeconds;
            const float acceleration = 1.0f + std::min(flyTime, 3.0f) * 0.5f;
            newEye += glm::normalize(move) * movementSpeed * acceleration * (shift ? 2.0f : 1.0f) * dtSeconds;
        }
        else
        {
            flyTime = 0.0f;
        }

        // Con el clic derecho pulsado la rueda cambia la velocidad de vuelo
        if (scroll != 0.0f)
        {
            SetMovementSpeed(movementSpeed * std::pow(1.2f, scroll));
            speedOverlayTime = 1.5f;
        }

        pivot = newEye + front * distance;
        break;
    }
    case NavMode::Orbit:
        yaw += mouseDelta.x * mouseSensitivity;
        pitch = std::clamp(pitch - mouseDelta.y * mouseSensitivity, -PITCH_LIMIT, PITCH_LIMIT);
        UpdateCameraVectors();
        break;
    case NavMode::Pan:
    {
        // Más rápido cuanto más lejos del pivote; Shift multiplica el desplazamiento
        const float panSpeed = 0.015f * std::max(1.0f, distance * 0.25f) * (shift ? 2.5f : 1.0f);
        pivot -= right * (mouseDelta.x * panSpeed);
        pivot += up * (mouseDelta.y * panSpeed);
        break;
    }
    case NavMode::Zoom:
        distance = std::clamp(distance * std::exp(-(mouseDelta.x - mouseDelta.y) * 0.006f), MIN_DISTANCE, MAX_DISTANCE);
        break;
    case NavMode::None:
    default:
        break;
    }

    // Rueda: zoom hacia el pivote, proporcional a la distancia (más lento cuanto más cerca)
    if (navMode != NavMode::Fly && scroll != 0.0f && viewportHovered && !gizmoInUse)
    {
        animating = false;
        distance = std::clamp(distance * std::pow(0.88f, scroll), MIN_DISTANCE, MAX_DISTANCE);
    }

    // F sola encuadra la selección; con Ctrl es Align With View / Move To View
    if (viewportHovered && input->GetKeyDown(SDL_SCANCODE_F) && !input->IsCtrl() && !alt && !shift)
    {
        FrameSelection();
    }

    UpdateAnimation(dtSeconds);
    SyncTransform();
}

void CameraComponent::FrameSelection()
{
    AABB bounds;
    for (const GameObject* object : Engine::GetInstance().scene->GetTopLevelSelection())
    {
        bounds.Enclose(FocusBounds(*object));
    }
    FrameBounds(bounds);
}

void CameraComponent::UpdateAnimation(float dtSeconds)
{
    if (!animating) return;

    // Aproximación exponencial: ~95 % del recorrido en 0,2 s, independiente de los FPS
    const float t = 1.0f - std::exp(-dtSeconds * 15.0f);
    pivot += (targetPivot - pivot) * t;
    distance += (targetDistance - distance) * t;
    yaw += ShortestAngle(yaw, targetYaw) * t;
    pitch += (targetPitch - pitch) * t;
    UpdateCameraVectors();

    const float tolerance = 1e-3f * std::max(1.0f, distance);
    const bool done = glm::length(targetPivot - pivot) < tolerance && std::abs(targetDistance - distance) < tolerance &&
        std::abs(ShortestAngle(yaw, targetYaw)) < 0.01f && std::abs(targetPitch - pitch) < 0.01f;
    if (done)
    {
        pivot = targetPivot;
        distance = targetDistance;
        yaw = targetYaw;
        pitch = targetPitch;
        UpdateCameraVectors();
        animating = false;
    }
}

void CameraComponent::SyncTransform()
{
    if (transform) transform->SetPosition(pivot - front * distance);
}

void CameraComponent::UpdateCameraVectors()
{
    glm::vec3 newFront;
    newFront.x = std::cos(glm::radians(yaw)) * std::cos(glm::radians(pitch));
    newFront.y = std::sin(glm::radians(pitch));
    newFront.z = std::sin(glm::radians(yaw)) * std::cos(glm::radians(pitch));

    front = glm::normalize(newFront);
    right = glm::normalize(glm::cross(front, worldUp));
    up = glm::normalize(glm::cross(right, front));
}

glm::mat4 CameraComponent::GetViewMatrix() const
{
    if (!IsEditorCamera())
    {
        // Cámaras de juego: la vista sale de su TransformComponent (posición + rotación del Inspector)
        const glm::mat4 worldMat = owner ? owner->GetWorldMatrix() : glm::mat4(1.0f);
        const glm::vec3 camPos = glm::vec3(worldMat[3]);
        const glm::vec3 camForward = glm::normalize(-glm::vec3(worldMat[2])); // -Z local es hacia adelante en OpenGL
        const glm::vec3 camUp = glm::normalize(glm::vec3(worldMat[1]));      // +Y local es hacia arriba
        return glm::lookAt(camPos, camPos + camForward, camUp);
    }

    const glm::vec3 eye = pivot - front * distance;
    return glm::lookAt(eye, eye + front, up);
}

glm::mat4 CameraComponent::GetProjectionMatrix(float aspectRatio) const
{
    // Valores protegidos: un aspect ratio 0 o near >= far darían una matriz inválida
    const float safeAspect = (aspectRatio > 0.0f) ? aspectRatio : 1.0f;
    const float safeNear = std::max(nearPlane, 0.001f);
    const float safeFar = std::max(farPlane, safeNear + 0.01f);

    if (orthographic)
    {
        if (IsEditorCamera())
        {
            // Mismo alto visible que la perspectiva a la distancia del pivote (al alternar, el encuadre casi no cambia).
            // Los planos acompañan al zoom para que ni la escena ni la rejilla lateral se corten al alejarse mucho
            const float halfHeight = std::max(GetHalfHeightAtPivot(), 0.001f);
            const float halfWidth = halfHeight * safeAspect;
            const float editorFar = std::max(safeFar, distance * 4.0f);
            return glm::ortho(-halfWidth, halfWidth, -halfHeight, halfHeight, -editorFar, editorFar);
        }
        const float halfHeight = std::max(orthoSize, 0.001f);
        return glm::ortho(-halfHeight * safeAspect, halfHeight * safeAspect, -halfHeight, halfHeight, safeNear, safeFar);
    }
    if (IsEditorCamera())
    {
        const float editorFar = std::max(safeFar, distance * 4.0f);
        const float editorNear = std::max(safeNear, editorFar * 1e-5f);
        return glm::perspective(glm::radians(std::clamp(fov, 1.0f, 179.0f)), safeAspect, editorNear, editorFar);
    }
    return glm::perspective(glm::radians(std::clamp(fov, 1.0f, 179.0f)), safeAspect, safeNear, safeFar);
}

Frustum CameraComponent::GetFrustum(float aspectRatio) const
{
    return Frustum(GetProjectionMatrix(aspectRatio) * GetViewMatrix());
}

glm::vec3 CameraComponent::GetWorldPosition() const
{
    if (IsEditorCamera()) return pivot - front * distance;
    return owner ? glm::vec3(owner->GetWorldMatrix()[3]) : glm::vec3(0.0f);
}

Ray CameraComponent::ScreenPointToRay(float mouseX, float mouseY, float width, float height, float* outLength) const
{
    // Píxel -> coordenadas normalizadas [-1, 1] (en pantalla la Y crece hacia abajo)
    const float x = (2.0f * mouseX) / width - 1.0f;
    const float y = 1.0f - (2.0f * mouseY) / height;

    // Se deshacen proyección y vista para un punto del plano cercano y otro del lejano (perspectiva u ortográfica)
    const glm::mat4 inverseViewProjection = glm::inverse(GetProjectionMatrix(width / height) * GetViewMatrix());
    glm::vec4 nearPoint = inverseViewProjection * glm::vec4(x, y, -1.0f, 1.0f);
    glm::vec4 farPoint = inverseViewProjection * glm::vec4(x, y, 1.0f, 1.0f);
    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;

    if (outLength) *outLength = glm::length(glm::vec3(farPoint - nearPoint));
    return Ray(glm::vec3(nearPoint), glm::vec3(farPoint - nearPoint));
}

GameObject* CameraComponent::PickAt(float mouseX, float mouseY, float width, float height)
{
    Scene* scene = Engine::GetInstance().scene.get();
    if (scene == nullptr || width <= 0.0f || height <= 0.0f) return nullptr;

    // Solo cuenta lo que está entre los planos cercano y lejano (lo que se ve)
    float length = 0.0f;
    const Ray ray = ScreenPointToRay(mouseX, mouseY, width, height, &length);
    return scene->PickObject(ray, length);
}

void CameraComponent::FocusOnObject(GameObject* target)
{
    if (target) FrameBounds(FocusBounds(*target));
}

void CameraComponent::FrameBounds(const AABB& bounds)
{
    if (!bounds.IsValid()) return;

    // Distancia a la que la esfera que envuelve la caja cabe en el campo de visión
    const float radius = std::max(glm::length(bounds.GetSize()) * 0.5f, 0.05f);
    const float halfFov = glm::radians(std::clamp(fov, 1.0f, 179.0f)) * 0.5f;
    AnimateTo(bounds.GetCenter(), radius / std::sin(halfFov), yaw, pitch);
}

void CameraComponent::FrameBoundsInstant(const AABB& bounds, float viewYaw, float viewPitch)
{
    if (!bounds.IsValid())
    {
        ResetCamera();
        return;
    }

    const float radius = std::max(glm::length(bounds.GetSize()) * 0.5f, 0.5f);
    const float halfFov = glm::radians(std::clamp(fov, 1.0f, 179.0f)) * 0.5f;
    orthographic = false;
    pivot = bounds.GetCenter();
    distance = std::clamp((radius / std::sin(halfFov)) * 0.85f, MIN_DISTANCE, MAX_DISTANCE);
    yaw = viewYaw;
    pitch = std::clamp(viewPitch, -PITCH_LIMIT, PITCH_LIMIT);
    animating = false;
    UpdateCameraVectors();
    SyncTransform();
}

void CameraComponent::AnimateTo(const glm::vec3& newPivot, float newDistance, float newYaw, float newPitch)
{
    targetPivot = newPivot;
    targetDistance = std::clamp(newDistance, MIN_DISTANCE, MAX_DISTANCE);
    targetYaw = newYaw;
    targetPitch = std::clamp(newPitch, -PITCH_LIMIT, PITCH_LIMIT);
    animating = true;
}

void CameraComponent::AlignViewToAxis(const glm::vec3& axisSide)
{
    if (glm::length(axisSide) < 1e-6f) return;

    // La cámara se pone en el lado 'axisSide' del pivote y mira en la dirección contraria
    const glm::vec3 dir = -glm::normalize(axisSide);
    const float newPitch = glm::degrees(std::asin(std::clamp(dir.y, -1.0f, 1.0f)));
    // Desde arriba o abajo el yaw no sale de la dirección: -90 deja -Z hacia arriba de la pantalla
    const float newYaw = (std::abs(dir.y) > 0.99f) ? -90.0f : glm::degrees(std::atan2(dir.z, dir.x));
    AnimateTo(pivot, distance, yaw + ShortestAngle(yaw, newYaw), newPitch);
}

void CameraComponent::LookAtFrom(const glm::vec3& eye, const glm::vec3& target)
{
    const glm::vec3 offset = target - eye;
    const float newDistance = glm::length(offset);
    if (newDistance < 1e-6f) return;

    const glm::vec3 dir = offset / newDistance;
    const float newPitch = std::clamp(glm::degrees(std::asin(std::clamp(dir.y, -1.0f, 1.0f))), -PITCH_LIMIT, PITCH_LIMIT);
    // Mirando casi en vertical el yaw no sale de la dirección: se conserva
    const float newYaw = (std::abs(dir.y) > 0.99f) ? yaw : glm::degrees(std::atan2(dir.z, dir.x));
    AnimateTo(target, std::clamp(newDistance, MIN_DISTANCE, MAX_DISTANCE), yaw + ShortestAngle(yaw, newYaw), newPitch);
}

void CameraComponent::ResetCamera()
{
    // Posición (0, 1, 5) mirando hacia -Z
    fov = 45.0f;
    orthographic = false;
    yaw = -90.0f;
    pitch = 0.0f;
    distance = 5.0f;
    pivot = glm::vec3(0.0f, 1.0f, 0.0f);
    animating = false;
    UpdateCameraVectors();
    SyncTransform();
}

void CameraComponent::SetMovementSpeed(float speed)
{
    movementSpeed = std::clamp(speed, MIN_FLY_SPEED, MAX_FLY_SPEED);
}

void CameraComponent::SetOrbitDistance(float dist)
{
    distance = std::clamp(dist, MIN_DISTANCE, MAX_DISTANCE);
    animating = false;
    SyncTransform();
}

void CameraComponent::SetPivot(const glm::vec3& newPivot)
{
    pivot = newPivot;
    animating = false;
    SyncTransform();
}
