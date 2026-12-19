# Tutoriais Direct3D 11 em C# sobre o prisma

Nós pegámos nos sete primeiros tutoriais do DirectX SDK (Direct3D 11) e escrevemo-los como scripts C# que correm na
máquina virtual do zenc, por cima da camada gráfica do prisma. O mesmo script corre em OpenGL, Vulkan e Direct3D 12.

A grande vantagem: compilamos o programa de C++ **uma vez** e, depois disso, mudar um tutorial é editar um `.cs` e
voltar a correr. Não há mais builds.

Os tutoriais seguem os originais (`Tutorial01.cpp` a `Tutorial07.cpp`, licença MIT da Microsoft, ver
`LICENSE-DirectX-SDK`): mesmos dados, mesmas matrizes, mesma ordem de chamadas, sempre que o prisma o permite.

## O que há aqui

```
tutorials/dx11/
  Tutorial01 ... Tutorial07/   um script por tutorial (TutorialNN.cs) e os shaders em GLSL (shaders/)
  common/DxMath.cs             as matrizes do DirectXMath (XMMatrixLookAtLH, XMMatrixPerspectiveFovLH, ...)
  common/Dds.cs                leitor de ficheiros .dds (faz o papel de CreateDDSTextureFromFile)
  media/seafloor.dds           a textura do Tutorial 7
  tools/build_shaders.sh       compila todos os shaders (um comando)
  tools/run.sh                 corre um tutorial
  tools/compare.py             corre tudo nos três backends e compara as imagens
  LICENSE-DirectX-SDK
```

## 1. Compilar o programa uma vez

Precisamos do `prisma_cs`, que é a linha de comandos do zenc com as funções do prisma (`zp_...`) ligadas. A partir
da pasta do prisma, com o zenc ao lado (`../zenc`):

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPRISMA_ZENC=ON
cmake --build build -j2 --target prisma_cs spirv-cross
```

Para ter o Direct3D 12 no Linux também é preciso o vkd3d-proton; as instruções estão em `docs/D3D12_DRIVER.md`
(`-DPRISMA_D3D12=ON -DPRISMA_D3D12_HEADERS=...`). No Linux, o Direct3D 12 só corre sem janela (ver mais abaixo).

O resultado fica em `build/bindings/zenc/prisma_cs`. Se o `ZENC_DIR` estiver noutro sítio, passamos
`-DZENC_DIR=/caminho/do/zenc`.

## 2. Compilar os shaders

Os shaders estão escritos em GLSL 450. Um só comando transforma-os em pacotes `.zps` (SPIR-V mais GLSL e ESSL), que
os scripts carregam com `zp_shader_load`:

```
sh tutorials/dx11/tools/build_shaders.sh
```

Precisa do `glslangValidator` no PATH (pacote `glslang-tools`) e do `spirv-cross` compilado no passo anterior. Os
`.zps` ficam ao lado dos fontes e não vão para o git.

## 3. Correr um tutorial

```
sh tutorials/dx11/tools/run.sh <1-7> <gl|vulkan|d3d12> [frames N] [time T] [--shot ficheiro.png]
```

| Argumento | O que faz |
|---|---|
| `gl`, `vulkan`, `d3d12` | o backend |
| `frames N` | desenha N imagens e sai; **sem janela** (offscreen), só no Linux por enquanto |
| `time T` | fixa o tempo da animação em T segundos (o original usa o relógio) |
| `--shot ficheiro.png` | grava a última imagem em PNG |

Sem `frames`, abre uma janela de 800x600 e anima até a fechares. Por exemplo, sem janela:

```
sh tutorials/dx11/tools/run.sh 7 gl frames 1 time 1.0 --shot /tmp/t7.png
```

O Direct3D 12 e o Vulkan sem janela no Linux passam pelo `docs/notes/d3d12/run-d3d12.sh` (prepara o vkd3d-proton e
tira o `DISPLAY`):

```
sh docs/notes/d3d12/run-d3d12.sh sh tutorials/dx11/tools/run.sh 7 d3d12 frames 1 time 1.0 --shot /tmp/t7.png
```

Por baixo, o `run.sh` faz isto (o script não sabe onde está, por isso o programa exporta `PRISMA_CS_DIR`, a pasta do
script, e é daí que ele vai buscar os shaders):

```
prisma_cs run --lib bindings/zenc/ZPrisma.cs --lib tutorials/dx11/common/DxMath.cs --lib tutorials/dx11/common/Dds.cs \
    tutorials/dx11/Tutorial07/Tutorial07.cs gl frames 1
```

As `--lib` vêm antes do script; os argumentos do tutorial vêm depois.

## 4. Como ler um tutorial

Todos têm a mesma forma. Em Direct3D 11 o desenho acontece quando chamamos `Draw` com o estado que pusemos no
contexto. No prisma o estado vive em objetos que criamos uma vez e em passes que abrimos a cada imagem:

1. **Abrir**: `zp_open(driver, título, 800, 600, false)`. Faz o papel de `D3D11CreateDevice` mais o swap chain.
2. **Criar** (uma vez): shaders (`zp_shader_load`), buffers, texturas, amostrador e o **pipeline**
   (`zp_pipeline_begin`, as definições, `zp_pipeline_make`). Um pipeline junta o que em D3D11 é o input layout, os
   shaders, a topologia, o rasterizador, o depth-stencil e o blend.
3. **A cada imagem**: `zp_frame_begin` (também trata dos eventos da janela), atualizar os buffers, abrir o passe
   (`zp_pass_window` + `zp_pass_open`), ligar e desenhar, `zp_pass_close`, e por fim `zp_frame_end` e `zp_present`.
4. **Fechar**: destruir o que criámos e `zp_close`.

Regras do prisma que se notam nos tutoriais:

* **Dentro de um passe não se atualizam buffers.** Em D3D11 o `UpdateSubresource` pode vir entre dois `Draw`; aqui
  não. Por isso, quando o original desenha duas vezes com constantes diferentes (Tutoriais 5 e 6), nós usamos um
  buffer de constantes por desenho e escrevemos todos antes de abrir o passe.
* **Os três backends cortam o espaço como o Direct3D**: profundidade de 0 a 1 e o eixo y para cima. Por isso as
  matrizes do `DxMath.cs` seguem para os shaders tal como estão, sem conversões. Este é o único sítio onde o dizemos.
* **A janela já traz o buffer de profundidade.** O `CreateTexture2D(D24S8)` mais `CreateDepthStencilView` do
  original não precisa de equivalente: `zp_pass_window(r, g, b, a, clearDepth)` limpa cor e profundidade.
* **Sem conversão sRGB** no passe da janela, como num swap chain `R8G8B8A8_UNORM`.
* Faces: o D3D11 trata por defeito o sentido horário como frente e corta as traseiras. Em todos os pipelines
  usamos `zp_pipeline_raster(ZP_CULL_BACK, ZP_FRONT_CW, false)`.

### De HLSL para GLSL

| HLSL | GLSL |
|---|---|
| `mul(v, M)` | `v * M` |
| `cbuffer X : register(bN)` | `layout(set = 0, binding = N, std140) uniform X { ... };` |
| `matrix World;` | `mat4 World;` |
| `Texture2D t : register(t0); SamplerState s : register(s0);` e `t.Sample(s, uv)` | `layout(set = 1, binding = 0) uniform sampler2D t;` e `texture(t, uv)` |
| `float4 Pos : POSITION` | `layout(location = 0) in vec3 Pos;` |
| `: SV_POSITION` | `gl_Position` |
| `: SV_Target` | `layout(location = 0) out vec4 oColor;` |
| `saturate(x)` | `clamp(x, 0.0, 1.0)` |
| vários pontos de entrada (`VS`, `PS`, `PSSolid`) num ficheiro | um ficheiro por shader, cada um com `main` |

Duas notas que explicam porque é que as contas dão certo:

* O CPU envia `XMMatrixTranspose(M)`, tal como o original. No `std140` a `mat4` lê-se por colunas, por isso o `mat4` do
  GLSL fica igual à `M` do DirectXMath, e `v * M` é exatamente o `mul(v, M)` do HLSL.
* O layout de vértices dos Tutoriais 2 a 7 é `R32G32B32_FLOAT` lido como `float4`. No GLSL declaramos `in vec3` e
  fazemos `vec4(Pos, 1.0)`, que é o `w = 1` que o D3D põe sozinho.

## Tutorial 1: o básico

Abre a janela e limpa-a a azul meia-noite (`MidnightBlue`). Não desenha nada.

| Direct3D 11 | ZPrisma |
|---|---|
| `D3D11CreateDevice`, `CreateSwapChainForHwnd` | `zp_open` |
| `PeekMessage`, `DispatchMessage` | `zp_should_close`, `zp_frame_begin` |
| `GetBuffer`, `CreateRenderTargetView`, `OMSetRenderTargets` | `zp_pass_window` (o destino é a janela) |
| `ClearRenderTargetView(..., MidnightBlue)` | a cor de `zp_pass_window` e `zp_pass_open` |
| `Present(0, 0)` | `zp_frame_end` e `zp_present` (a sincronização vertical é a da janela; `zp_set_vsync(false, false)` desliga-a) |
| `CleanupDevice` | `zp_close` |

HLSL para GLSL: não há shaders.

## Tutorial 2: desenhar um triângulo

Um buffer com três vértices, um vertex shader que os deixa passar e um pixel shader que devolve amarelo.

| Direct3D 11 | ZPrisma |
|---|---|
| `D3DCompileFromFile` + `CreateVertexShader` / `CreatePixelShader` | `zp_shader_load` (o `.zps` já compilado) |
| `CreateInputLayout`, `IASetInputLayout` | `zp_pipeline_vertex_buffer`, `zp_pipeline_attribute` |
| `IASetPrimitiveTopology(TRIANGLELIST)` | `zp_pipeline_topology(ZP_TOPOLOGY_TRIANGLES)` |
| `CreateBuffer` com `D3D11_BIND_VERTEX_BUFFER` e dados iniciais | `zp_buffer_create(ZP_BUFFER_VERTEX, ...)`, `zp_buffer_update_f32` |
| `IASetVertexBuffers` | `zp_bind_vertex_buffer` |
| `VSSetShader`, `PSSetShader` (e o resto do estado por defeito) | `zp_pipeline_begin`, as definições, `zp_pipeline_make`, `zp_bind_pipeline` |
| `Draw(3, 0)` | `zp_draw(3, 0, 1, 0)` |

HLSL para GLSL: `VS` passa a posição, `PS` devolve `vec4(1, 1, 0, 1)`. O triângulo tem de aparecer com a ponta para
cima, o que confirma que o sentido horário é a frente.

## Tutorial 3: shaders

No original, a diferença para o 2 é só a forma de falar de shaders (ficheiros `.fx`, pontos de entrada `VS` e `PS`).
O programa e a imagem são os mesmos; o nosso `Tutorial03.cs` só muda o título da janela. A ligação entre as chamadas
é a do Tutorial 2.

Em vez de um ficheiro com `VS` e `PS`, temos dois ficheiros GLSL, `Tutorial03.vert` e `Tutorial03.frag`, cada um com o
seu `main`, e dois `.zps`.

## Tutorial 4: espaços 3D

Um cubo de oito vértices com cor, índices de 16 bits e três matrizes (mundo, vista, projeção) num buffer de
constantes. O cubo gira em torno de y com `XMMatrixRotationY(t)`.

| Direct3D 11 | ZPrisma |
|---|---|
| `CreateBuffer` com `D3D11_BIND_INDEX_BUFFER` | `zp_buffer_create(ZP_BUFFER_INDEX, ...)`, `zp_buffer_update_u16` |
| `IASetIndexBuffer(R16_UINT)` | `zp_bind_index_buffer` |
| `CreateBuffer` com `D3D11_BIND_CONSTANT_BUFFER` | `zp_buffer_create(ZP_BUFFER_UNIFORM, ...)` |
| `UpdateSubresource` | `zp_buffer_update_f32` (antes do passe) |
| `VSSetConstantBuffers(0, ...)` | `zp_bind_uniform_buffer(0, buffer, 0, tamanho)` |
| `DrawIndexed(36, 0, 0)` | `zp_draw_indexed(36, 0, 1, 0, 0)` |
| `XMMatrixRotationY`, `XMMatrixLookAtLH`, `XMMatrixPerspectiveFovLH`, `XMMatrixTranspose` | os mesmos nomes em `DxMath` |
| sem buffer de profundidade | `zp_pipeline_depth(false, false, ...)` |

HLSL para GLSL: três `mul` seguidos passam a `v * World * View * Projection`; a cor segue do vertex para o
pixel shader com um `layout(location = 0)` de saída e de entrada.

## Tutorial 5: profundidade e dois cubos

Um segundo cubo, pequeno, que gira sobre si e orbita o primeiro:
`World2 = Scale(0.3) * RotationZ(-t) * Translation(-4, 0, 0) * RotationY(-2t)`.

| Direct3D 11 | ZPrisma |
|---|---|
| `CreateTexture2D(D24_UNORM_S8_UINT)`, `CreateDepthStencilView`, `OMSetRenderTargets(rtv, dsv)` | já vem com `zp_pass_window` |
| `ClearDepthStencilView(1.0)` | o `clearDepth` de `zp_pass_window` |
| depth-stencil por defeito (teste ligado, `LESS`) | `zp_pipeline_depth(true, true, ZP_COMPARE_LESS)` |
| `UpdateSubresource` + `DrawIndexed`, duas vezes | **dois** buffers de constantes, escritos antes do passe; `zp_bind_uniform_buffer` + `zp_draw_indexed`, duas vezes |
| `mScale * mSpin * mTranslate * mOrbit` | `XMMatrixMultiply` encadeado |

Sem o teste de profundidade, o cubo que passa por trás ficaria por cima do da frente; com ele, fica escondido.

## Tutorial 6: iluminação

O cubo passa a ter normais (24 vértices) e é iluminado por duas luzes direcionais: uma branca fixa e uma vermelha
que roda. Cada luz aparece como um cubo pequeno, desenhado com cor sólida por um segundo pixel shader.

| Direct3D 11 | ZPrisma |
|---|---|
| `CreatePixelShader` (`PS` e `PSSolid`) | dois shaders e dois pipelines (`zp_pipeline_make` duas vezes) |
| `PSSetConstantBuffers(0, ...)` | o mesmo `zp_bind_uniform_buffer(0, ...)` serve os dois estágios |
| `UpdateSubresource` entre desenhos | três buffers de constantes (cubo e duas luzes), escritos antes do passe |
| `XMVector3Transform(luz, RotationY(-2t))` | `DxMath.XMVector3Transform` |
| `XMMatrixTranslationFromVector(5 * luz)` | `DxMath.XMMatrixTranslationFromVector` |

HLSL para GLSL: o `cbuffer` tem três matrizes e vetores; no `std140` o `vec4 vLightDir[2]` ocupa 2 vezes 16 bytes,
tal como no HLSL, por isso o buffer tem 272 bytes nos dois lados. A normal sai do vertex shader como
`(vec4(Norm, 1.0) * World).xyz`, igual ao `mul(float4(Norm, 1), World).xyz` do original. O `PS` soma
`clamp(dot(luz.xyz, N) * corDaLuz, 0, 1)` das duas luzes e põe o alfa a 1.

## Tutorial 7: texturas

Um cubo com a textura `seafloor.dds`, multiplicada por uma cor que muda com o tempo:
`vMeshColor = ((sin t + 1) / 2, (cos 3t + 1) / 2, (sin 5t + 1) / 2, 1)`. As matrizes vão em três buffers, como no
original: vista (nunca muda), projeção (muda ao redimensionar) e mundo mais cor (muda a cada imagem).

| Direct3D 11 | ZPrisma |
|---|---|
| `CreateDDSTextureFromFile` | `Dds.Load` (lê o cabeçalho e carrega cada mip com `zp_texture_update`) |
| `CreateSamplerState(MIN_MAG_MIP_LINEAR, WRAP)` | `zp_sampler_create(LINEAR, LINEAR, MIP_LINEAR, REPEAT, REPEAT, REPEAT, 1.0, -1)` |
| `PSSetShaderResources(0, ...)` e `PSSetSamplers(0, ...)` | `zp_bind_texture(0, textura, amostrador)` (uma só chamada) |
| `VSSetConstantBuffers(0..2)`, `PSSetConstantBuffers(2)` | `zp_bind_uniform_buffer(0..2, ...)` |

HLSL para GLSL: a textura e o amostrador separados do HLSL são um só `sampler2D` no GLSL (`set = 1, binding = 0`).
O `seafloor.dds` é RGBA de 8 bits, 256x256, com um só mip. `Dds.cs` lê o cabeçalho e escolhe `ZP_FORMAT_RGBA8`
(máscaras `ff`, `ff00`, `ff0000`, `ff000000`); entende também DXT1 a DXT5, e recusa cubos e volumes.

## 5. Comparar os backends

```
python3 -I tutorials/dx11/tools/compare.py --host build/bindings/zenc/prisma_cs --out /pasta/das/imagens \
    --wrapper "sh docs/notes/d3d12/run-d3d12.sh"
```

Corre cada tutorial nos três backends com `time 1.0`, grava as imagens e mostra o maior desvio por canal (0 a 255) e o
número de pixels diferentes, para cada par.

Resultado que nós medimos (800x600, uma imagem, `time 1.0`):

| Tutorial | gl / vulkan | gl / d3d12 | vulkan / d3d12 |
|---|---|---|---|
| 1, 2, 3, 6 | 0 e 0 | 0 e 0 | 0 e 0 |
| 4 | 1 e 20 | 1 e 20 | 0 e 0 |
| 5 | 1 e 65 | 1 e 65 | 0 e 0 |
| 7 | 1 e 2986 | 1 e 2989 | 1 e 15 |

(maior desvio e pixels diferentes.) A diferença máxima é de uma unidade num canal: arredondamento da
interpolação, ou do filtro de textura no Tutorial 7.

## 6. Diferenças em relação aos originais

* Os shaders são GLSL, compilados antes para `.zps`; os originais são HLSL compilados em tempo de execução com o
  `D3DCompileFromFile`.
* O `seafloor.dds` é lido por `Dds.cs` (o original usa a `DDSTextureLoader`).
* Não tratamos o redimensionamento da janela, tal como o original (a janela dele também não se redimensiona).
* O tempo vem de `zp_time`, que conta desde que o dispositivo abre (o original conta desde o primeiro
  `GetTickCount64`). `time T` fixa-o.
* `Present(0, 0)`: nós não desligamos a sincronização vertical; para isso, `zp_set_vsync(false, false)`.
* O modo sem janela (`frames N` e o `compare.py`) só existe no Linux por enquanto. No Windows os tutoriais correm numa janela, e isso ainda não foi verificado: só o Linux foi.
