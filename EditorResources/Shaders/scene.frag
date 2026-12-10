#version 460 core
out vec4 FragColor;
in vec3 FragPos;
in vec3 Normal;
in vec2 TexCoords;
uniform vec4 uColor;
uniform bool uUseTexture;
uniform bool uLighting;
uniform sampler2D uTexture;
void main()
{
   vec4 objectColor = uColor;
   if (uUseTexture) {
       objectColor *= texture(uTexture, TexCoords);
   }

   // Alpha Test: Descarte de píxeles transparentes para corte de profundidad correcto
   if (objectColor.a < 0.05)
       discard;

   vec3 result = objectColor.rgb;
   if (uLighting) {
       vec3 lightDir = normalize(vec3(1.0, 1.0, 1.0));
       vec3 norm = normalize(Normal);
       float ambientStrength = 0.25;
       vec3 ambient = ambientStrength * vec3(1.0);
       float diff = max(dot(norm, lightDir), 0.0);
       vec3 diffuse = diff * vec3(1.0);
       result = (ambient + diffuse) * objectColor.rgb;
   }
   FragColor = vec4(result, objectColor.a);
}
