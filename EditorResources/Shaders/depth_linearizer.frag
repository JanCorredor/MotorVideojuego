#version 460 core
out vec4 FragColor;
in vec2 TexCoords;

uniform sampler2D depthMap;
uniform float nearPlane;
uniform float farPlane;

float LinearizeDepth(float depth) {
	float z = depth * 2.0 - 1.0; // De [0, 1] a NDC [-1, 1]
	return (2.0 * nearPlane * farPlane) / (farPlane + nearPlane - z * (farPlane - nearPlane));
}

void main() {
	float depthVal = texture(depthMap, TexCoords).r;
    
	// Convertir a profundidad lineal en unidades del mundo
	float linearDepth = LinearizeDepth(depthVal);
    
	// Normalizar respecto a una distancia visiva razonable (ej. hasta 50 unidades)
	// o escalar exponencialmente para resaltar el degradado de grises
	float c = linearDepth / (farPlane * 0.1); // Multiplicar por un factor para ajustar la sensibilidad
	c = clamp(c, 0.0, 1.0);

	FragColor = vec4(vec3(c), 1.0);
}
