# Maruja Engine v0.2.0

**Maruja** es un motor de videojuegos 3D en C++ desarrollado para la asignatura *Motores de Videojuegos* (3.º curso, CITM - UPC). Esta versión corresponde a la entrega 2, el editor del motor: recursos propios en `Library/`, escenas serializables, Octree para el culling y el picking, y modo Play.

🔗 **Repositorio:** [MotorVideojuego en GitHub](https://github.com/JanCorredor/MotorVideojuego)

## 👥 Equipo
- **Rubén Mateo:** [Rubenmg0](https://github.com/Rubenmg0)
- **Marc Jiménez:** [MarcJM-00](https://github.com/MarcJM-00)
- **Jan Corredor:** [JanCorredor](https://github.com/JanCorredor)

---

## ▶️ Cómo usar el motor
Abre `MarujaEngine/MotorVideojuego.exe`. Al arrancar se carga la escena `Assets/Scenes/Street.scene` con `Street environment_V01.FBX`. La primera vez se genera `Library/` desde `Assets/` y los `.meta`, así que el arranque tarda un poco más.

- **Seleccionar:** clic sobre un objeto en la vista Scene o en Hierarchy. El seleccionado se resalta con un contorno.
- **Jerarquía:** clic derecho en Hierarchy para crear un vacío, un hijo vacío o borrar; arrastrar un objeto sobre otro lo emparenta.
- **Mesh y textura:** en el Inspector, desplegable o arrastrar una malla o textura desde la ventana Assets.
- **Cámara:** la Main Camera es un componente (FOV, near, far, perspectiva u ortográfica, culling).
- **Depuración del culling:** en el menú de la vista Scene (o en Configuration) se activan las AABB (verde si la Main Camera las ve, rojo si no), el frustum, los nodos del Octree y el rayo del picking.
- **Recursos:** soltar un fichero en la ventana lo copia a `Assets/` y lo importa; borrar en Assets borra también sus ficheros de `Library/`. La ventana Resources muestra las referencias de cada recurso.
- **Opciones de importación:** al seleccionar un asset en Assets, el Inspector muestra sus opciones (texturas: filtrado, wrap, flip X/Y; modelos: escala global, eje vertical, ignorar cámaras y luces) con Apply y Revert. Se guardan en su `.meta`.
- **Escenas:** File > Save Scene / Load Saved Scene (`.scene` en JSON).
- **Play:** Play, Pause y Stop en la barra superior; Stop devuelve la escena a su estado inicial.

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

## ✨ Funcionalidad adicional
Más allá de lo que pide la entrega:
- Deshacer y rehacer (Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z) de los cambios de escena, también después de un Play.
- Selección múltiple en Hierarchy y en la vista Scene (rectángulo), con edición del Transform de varios objetos a la vez.
- Gizmo de transformación (ImGuizmo) con modos local/global, pivote/centro y pasos.
- Step y escala de tiempo en el modo Play.
- Modos de render Shaded, Wireframe y Shaded Wireframe, y rejilla infinita.
- Cámaras ortográficas y display de destino para la vista Game.
- Ventana Assets con favoritos, miniaturas, renombrar y mover; buscador en Hierarchy (`casa,-ventana`).
- Copiar, pegar, reordenar y arrastrar componentes entre objetos.
- Importación de FBX, OBJ, DAE, 3DS y glTF, y de PNG, JPG, TGA, BMP y DDS.
- Perfilado con Tracy.

### Detalle de las funcionalidades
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
- Rejilla infinita, con tamaño de celda y distancia de fundido ajustables.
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

## 📝 Comentarios para el profesor
- Solo los objetos marcados como **Static** entran en el Octree; el resto se comprueba aparte. En `Street.scene` todas las mallas son Static. Las estadísticas del culling y del picking (nodos visitados, candidatos, triángulos) se ven en la ventana Configuration.
- `Library/` no va en el zip: se regenera al arrancar desde `Assets/` y los `.meta`, que conservan los UID para que las escenas sigan funcionando.
- El Play copia la escena en memoria y Stop la restaura sin escribir ficheros.
- Limitaciones conocidas: no se pueden deshacer las operaciones con ficheros (soltar desde el Explorador, borrar, renombrar o mover en Assets).

## 📄 Licencia
MIT, ver `LICENCE.md`. Las licencias de las librerías externas están en `Licencias/`.
