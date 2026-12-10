#version 460 core
in vec3 nearPoint;
in vec3 farPoint;
out vec4 FragColor;
uniform mat4 viewProjection;
uniform int planeAxis;      // 0: plano XZ | 1: plano XY | 2: plano ZY
uniform vec3 fadeOrigin;
uniform float fadeDistance;
uniform float lodHeight;    // distancia al plano: decide el espaciado
uniform float cellSize;     // espaciado base de la rejilla

float GridLine(vec2 coord, float spacing)
{
	vec2 c = coord / spacing;
	vec2 d = fwidth(c);
	vec2 g = abs(fract(c - 0.5) - 0.5) / max(d, vec2(1e-6));
	return 1.0 - min(min(g.x, g.y), 1.0);
}

void main()
{
	vec3 dir = farPoint - nearPoint;
	float denom = (planeAxis == 0) ? dir.y : ((planeAxis == 1) ? dir.z : dir.x);
	float origin = (planeAxis == 0) ? nearPoint.y : ((planeAxis == 1) ? nearPoint.z : nearPoint.x);
	if (abs(denom) < 1e-8) discard;
	float t = -origin / denom;
	if (t < 0.0 || t > 1.0) discard;

	vec3 p = nearPoint + t * dir;
	vec2 coord = (planeAxis == 0) ? p.xz : ((planeAxis == 1) ? p.xy : p.zy);

	// Profundidad del punto del plano: los objetos tapan la rejilla
	vec4 clip = viewProjection * vec4(p, 1.0);
	gl_FragDepth = (clip.z / clip.w) * 0.5 + 0.5;

	// Espaciado 10^n, mezclado suavemente con el nivel siguiente
	float lod = max(0.0, log(max(lodHeight / cellSize, 1e-3)) / log(10.0) - 0.35);
	float spacing = cellSize * pow(10.0, floor(lod));
	float blend = fract(lod);

	float dist = length(p - fadeOrigin);
	float minorFade = 1.0 - smoothstep(fadeDistance * 0.15, fadeDistance * 0.6, dist);
	float minor = GridLine(coord, spacing) * (1.0 - blend) * minorFade;
	float major = GridLine(coord, spacing * 10.0);
	float alpha = max(minor * 0.30, major * 0.50) * (1.0 - smoothstep(fadeDistance * 0.35, fadeDistance, dist));
	if (alpha < 0.01) discard;
	FragColor = vec4(vec3(0.62), alpha);
}
