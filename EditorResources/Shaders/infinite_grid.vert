#version 460 core
layout (location = 0) in vec2 aPos;
uniform mat4 invViewProjection;
out vec3 nearPoint;
out vec3 farPoint;
vec3 Unproject(vec3 p)
{
	vec4 r = invViewProjection * vec4(p, 1.0);
	return r.xyz / r.w;
}
void main()
{
	nearPoint = Unproject(vec3(aPos, -1.0));
	farPoint = Unproject(vec3(aPos, 1.0));
	gl_Position = vec4(aPos, 0.0, 1.0);
}
