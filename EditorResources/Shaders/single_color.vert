#version 460 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
uniform float outlineWidth;

void main()
{
   vec4 clipPos = projection * view * model * vec4(aPos, 1.0);
   if (length(aNormal) > 1e-5)
   {
       vec3 worldNormal = normalize(mat3(transpose(inverse(model))) * aNormal);
       vec4 clipNormal = projection * view * vec4(worldNormal, 0.0);
       float len = length(clipNormal.xy);
       if (len > 1e-5)
       {
           clipPos.xy += (clipNormal.xy / len) * outlineWidth * clipPos.w;
       }
   }
   gl_Position = clipPos;
}
