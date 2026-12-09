# Maruja Engine

**Maruja** es un motor de videojuegos 3D en C++ desarrollado para la asignatura *Motores de Videojuegos* (3.º curso, CITM - UPC). Tiene un editor con ventanas acoplables, escenas de GameObjects con componentes, recursos importados por UID, Octree para el culling y el picking, y un modo Play que no toca los ficheros.

🔗 **Repositorio:** [MotorVideojuego en GitHub](https://github.com/JanCorredor/MotorVideojuego)

## 👥 Colaboradores
- **Rubén Mateo (Rubenmg0):** [https://github.com/Rubenmg0](https://github.com/Rubenmg0)
- **Marc Jiménez (MarcJM-00):** [https://github.com/MarcJM-00](https://github.com/MarcJM-00)
- **Jan Corredor (JanCorredor):** [https://github.com/JanCorredor](https://github.com/JanCorredor)

---

## 🛠️ Compilar y ejecutar
Requisitos: Windows, Visual Studio 2026 (generador `Visual Studio 18 2026`) y CMake 3.14 o superior. Las librerías (SDL3, glad, Dear ImGui docking, ImGuizmo, imnodes, assimp, DevIL, glm, nlohmann-json y Tracy) se descargan solas con vcpkg la primera vez.

```
cmake --preset default
cmake --build build --config Debug
```

También vale `BuildProject.bat`. El ejecutable queda en `build/Debug/MotorVideojuego.exe`, con la carpeta `EditorResources/` (fuentes e iconos) a su lado. La versión y el commit de la build se ven en **Help > About**.

## 📁 Proyecto
- `Assets/`: modelos (`Models/`), texturas (`Textures/`) y escenas (`Scenes/`). Cada asset tiene un `.meta` con su UID y sus opciones de importación. Los `.meta` se suben al repositorio.
- `Library/`: lo que el motor importa (mallas, texturas y modelos en formato propio) y el estado del editor de cada usuario. No se sube: se regenera desde `Assets/`.
- Escenas de ejemplo: `Street`, `Atalaya` y `Testing` (**File > Load Saved Scene**).

---

## 🚀 Funcionalidades

### Escena y GameObjects
- Jerarquía padre-hijo con orden entre hermanos. Componentes Transform, Mesh, Material y Camera.
- Selección múltiple (Ctrl alterna y Shift añade o selecciona un rango) con un objeto activo. Duplicar, borrar y arrastrar actúan sobre toda la selección.
- Escenas en `.scene` (JSON) que guardan las mallas y texturas por UID. Guardar sin cambios no reescribe el fichero.
- Objetos **Static** en un Octree configurable (máximo de objetos por nodo y profundidad) que acelera el frustum culling y el picking. Static no bloquea el Transform.
- Deshacer y rehacer (Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z) de lo que cambia la escena desde el editor, también después de un Play.

### Recursos
- Importación de FBX, OBJ, DAE, 3DS y glTF (assimp) y de PNG, JPG, TGA, BMP y DDS (DevIL) a `Library/`, con conteo de referencias: duplicar un modelo no duplica sus mallas.
- Opciones de importación en el Inspector del asset (escala, unidades, eje vertical, espejo y filtros de textura), con Apply y Revert.
- Arrastrar un fichero desde el Explorador de Windows lo copia a `Assets/` y lo importa.

### Render
- OpenGL 4.6 con modos Shaded, Wireframe y Shaded Wireframe, iluminación, test de profundidad y face culling.
- Rejilla infinita, con tamaño de celda y distancia de fundido ajustables, y ejes en el origen.
- Gizmos de depuración: AABB (verde si la Main Camera lo ve, rojo si no), caja de la selección, frustum, nodos del Octree y rayo del picking.
- Cámaras de juego en perspectiva u ortográficas, con frustum culling propio y display de destino. La vista Game muestra el display elegido.

### Editor (Dear ImGui)
- Ventanas acoplables con el layout guardado por usuario: Scene, Game, Hierarchy, Inspector, Console, Configuration, Assets y Resources.
- **Hierarchy:** crear, renombrar (F2), arrastrar para reordenar o emparentar, y buscador (`casa,-ventana` incluye y excluye).
- **Inspector:** componentes con copiar, pegar, reordenar y arrastrar a otro objeto. El Transform de varios objetos se edita a la vez, con escala proporcional.
- **Assets:** navegador con árbol, favoritos, miniaturas, selección múltiple, carpetas, renombrar, mover y borrar.
- **Console:** filtros por nivel, búsqueda y copia de mensajes.
- **Configuration:** FPS y ms, ventana, render, cámara, entrada, texturas, audio y hardware.

### Modo Play
- Play, Pause y Step con escala de tiempo. Play copia la escena en memoria y Stop la restaura sin escribir ficheros.

---

## 🎮 Controles

### Vista Scene
| Acción | Control |
| --- | --- |
| Volar | Clic derecho + WASD / QE (Shift x2, la rueda cambia la velocidad) |
| Orbitar alrededor del pivote | Alt + clic izquierdo |
| Desplazar | Clic central (Shift x2) o herramienta Vista (Q) con clic izquierdo |
| Acercar o alejar | Rueda o Alt + clic derecho |
| Encuadrar la selección | F |
| Seleccionar | Clic o rectángulo con clic izquierdo (Ctrl alterna, Shift añade) |
| Gizmo | W mover, E rotar, R escalar, Y todo; X local/global; Z pivote/centro; Ctrl = a pasos |
| Alinear con la vista | Ctrl+Shift+F (posición y orientación), Ctrl+Alt+F (solo posición) |

### Atajos generales
| Acción | Atajo |
| --- | --- |
| Nueva, abrir y guardar escena | Ctrl+N, Ctrl+O, Ctrl+S |
| Duplicar y borrar (con Scene o Hierarchy enfocada) | Ctrl+D, Supr |
| Deshacer y rehacer | Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z |
| Play/Stop, Pause y Step | Ctrl+P, Ctrl+Shift+P, Ctrl+Alt+P |
| Refrescar Assets | Ctrl+R |

---

## 📝 Limitaciones conocidas
- No se pueden deshacer las operaciones con ficheros: soltar un fichero desde el Explorador, ni borrar, renombrar o mover en Assets.
- Todavía no hay Hub de proyectos ni builds del juego.
