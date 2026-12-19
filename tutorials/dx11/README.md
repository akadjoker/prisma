# Tutoriais Direct3D 11 em C# sobre o prisma

Nós pegámos nos catorze tutoriais do DirectX SDK (Direct3D 11) e escrevemo-los como scripts C# que correm na
máquina virtual do zenc, por cima da camada gráfica do prisma. O mesmo script corre em OpenGL, Vulkan e Direct3D 12.

A grande vantagem: compilamos o programa de C++ **uma vez** e, depois disso, mudar um tutorial é editar um `.cs` e
voltar a correr. Não há mais builds.

Os tutoriais seguem os originais (`Tutorial01.cpp` a `Tutorial14.cpp`, licença MIT da Microsoft, ver
`LICENSE-DirectX-SDK`): mesmos dados, mesmas matrizes, mesma ordem de chamadas, sempre que o prisma o permite.

## O que há aqui

```
tutorials/dx11/
  Tutorial01 ... Tutorial14/   um script por tutorial (TutorialNN.cs) e os shaders em GLSL (shaders/)
  common/DxMath.cs             as matrizes, vetores e quaterniões do DirectXMath (XMMatrixLookAtLH, XMMatrixInverse, ...)
  common/Dds.cs                leitor de ficheiros .dds (faz o papel de CreateDDSTextureFromFile): 2D, cubos, DXT1-5, float32
  common/SdkMesh.cs            a parte do SDKmesh do DXUT que o tiny.sdkmesh precisa
  common/Camera.cs             CModelViewerCamera (e o arcball) do DXUT
  common/Controls.cs           as caixas de seleção, listas e barras deslizantes do DXUT, ligadas ao teclado
  common/SrgbTarget.cs         o alvo sRGB com profundidade e stencil e a cópia para a janela (Tutoriais 8 a 14)
  common/shaders/              os dois shaders dessa cópia
  media/seafloor.dds           a textura do Tutorial 7
  media/misc/                  seafloor.dds (DXT1, Tutorial 8), MarbleClouds.dds e NormTest.dds (Tutorial 14)
  media/Tiny/                  tiny.sdkmesh e Tiny_skin.dds (Tutoriais 9 a 14)
  media/Lobby/LobbyCube.dds    o mapa de ambiente em cubo (Tutorial 12)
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
sh tutorials/dx11/tools/run.sh <1-14> <gl|vulkan|d3d12> [frames N] [time T] [argumentos do tutorial] [--shot ficheiro.png]
```

| Argumento | O que faz |
|---|---|
| `gl`, `vulkan`, `d3d12` | o backend |
| `frames N` | desenha N imagens e sai; **sem janela** (offscreen), só no Linux por enquanto |
| `time T` | fixa o tempo da animação em T segundos (o original usa o relógio) |
| `--shot ficheiro.png` | grava a última imagem em PNG |
| argumentos do tutorial | os controlos dos Tutoriais 10 a 14, ver a secção "Controlos" |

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
    --lib tutorials/dx11/common/SdkMesh.cs --lib tutorials/dx11/common/Camera.cs --lib tutorials/dx11/common/Controls.cs \
    --lib tutorials/dx11/common/SrgbTarget.cs tutorials/dx11/Tutorial07/Tutorial07.cs gl frames 1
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
* **Sem conversão sRGB** no passe da janela, como num swap chain `R8G8B8A8_UNORM`. Isto vale para os Tutoriais 1 a 7.
  Os Tutoriais 8 a 14 usam o DXUT, que cria sempre um swap chain `R8G8B8A8_UNORM_SRGB` (`DXUT.cpp`,
  `DXUTApplyDefaultDeviceSettings`) e os tutoriais não o mudam. Por isso desenham para um alvo `RGBA8_SRGB` com
  profundidade e stencil `D24S8` (`common/SrgbTarget.cs`, um só auxiliar para os sete) e, no fim, um passe a ecrã
  inteiro copia-o para a janela. A cor de limpeza, o blend do Tutorial 14 e as texturas sem sRGB comportam-se como no
  original: o fundo `MidnightBlue` (0.098, 0.098, 0.439 em linear) sai com os bytes `(88, 88, 177)`. O passe de cópia
  lê o alvo com `texelFetch` (a leitura do alvo `SRGB` devolve o valor linear) e **volta a codificar** com a fórmula
  sRGB antes de escrever na janela `UNORM`; ler e escrever sem recodificar daria os bytes lineares (`(25, 25, 112)`). O
  alvo tem o tamanho da janela e é refeito se ela mudar de tamanho. Os alvos do prisma lêem-se com a origem em baixo
  (v = 0 em baixo, nos três backends), por isso o passe de cópia usa `uv = canto` sem inverter o eixo.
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

## Tutorial 8: índices de 32 bits e DXUT

O cubo do Tutorial 7 com três diferenças: os índices são de 32 bits, a textura é `misc/seafloor.dds` (DXT1, 256x256, 9
mips; **não** é o ficheiro do Tutorial 7) e o plano de corte distante passa a 100. O resto (cor que muda com o tempo) é igual, mas tem **um** buffer de constantes (`cbChangesEveryFrame`: mundo vezes vista vezes projeção, mundo e a cor) em vez dos três do Tutorial 7. A janela do DXUT (`DXUTInit`, `DXUTCreateWindow`, ...) é o `zp_open`.

| Direct3D 11 / DXUT | ZPrisma |
|---|---|
| `IASetIndexBuffer(R32_UINT)` | `zp_buffer_update_i32` no buffer de índices; `zp_bind_index_buffer` |
| `DXUTCreateShaderResourceViewFromFile` (DXT1) | `Dds.Load` (BC1; recusa-se com uma mensagem clara se `zp_caps_texture_bc()` for falso) |
| `XMMatrixRotationY(60 * XMConvertToRadians(t))` | `DxMath.XMConvertToRadians` |

## Tutorial 9: ficheiros SDKMESH

Desenha o `tiny.sdkmesh` (4432 vértices de 32 bytes: posição, normal, texcoord; 20523 índices de 32 bits; uma
malha, um subconjunto, um material com `Tiny_skin.dds`). A luz é `(-0.577, 0.577, -0.577)`; o cálculo da luz é no
vertex shader, como no original. Câmara parada em `(0, 3, -500)`.

| Direct3D 11 / DXUT | ZPrisma |
|---|---|
| `CDXUTSDKMesh::Create` | `SdkMesh.Create` (lê o ficheiro, cria os buffers e as texturas) |
| `GetVB11`, `GetIB11`, `GetIBFormat11`, `GetVertexStride` | `GetVB`, `GetIB`, `GetVertexStride` |
| `GetNumSubsets`, `GetSubset`, `GetPrimitiveType11`, `GetMaterial` | os mesmos nomes (a topologia sai em `ZP_TOPOLOGY_...`) |
| `IASetInputLayout` com `POSITION` em 0, `NORMAL` em 12 e `TEXCOORD` em 24 (o layout escrito em cada tutorial) | `zp_pipeline_vertex_buffer(0, GetVertexStride, ...)` e três `zp_pipeline_attribute`, escritos em cada tutorial com os mesmos desvios 0, 12 e 24 |
| `DrawIndexed(IndexCount, 0, VertexStart)` por subconjunto | `zp_draw_indexed(IndexCount, 0, 1, VertexStart, 0)`; um pipeline por subconjunto (cada um com a sua topologia) |

Nós **não** portámos `RenderMesh`/`Render` do SDKmesh: os tutoriais desenham o seu próprio ciclo de subconjuntos, e nós
fazemos o mesmo. Não há quadros nem animação, nem texturas de normais ou de especular (o `tiny.sdkmesh` não usa).
As texturas difusas da malha são carregadas **forçadas a sRGB** (o `CreateTextureFromFile(..., true)` do original é
`DDS_LOADER_FORCE_SRGB`), por isso a textura é descodificada para linear antes de iluminar. Como o alvo é sRGB (ver acima), a imagem final tem o mesmo brilho que no original.
O `Tiny_skin.dds` é `B8G8R8X8` e nós convertemos para RGBA8 no CPU (alfa 255). Se uma textura do material não carregar, o original guarda `ERROR_RESOURCE_VALUE` e o `RenderMesh` não liga nada; os tutoriais passariam esse valor tal como está ao shader. Aqui o `SdkMesh` escreve a falha, guarda `ERROR_RESOURCE_VALUE` e `GetDiffuseRV` devolve uma textura branca de 1x1.

## Tutorial 10: a câmara e o primeiro controlo

Tutorial 9 com o `CModelViewerCamera` (olho `(0, 3, -800)`, ponto `(0, 1, 0)`, campo de visão pi/4, planos 0.1 e 1000),
o modelo rodado `-90` graus em x, e dois controlos DXUT: a barra "Puffiness" (0 a 20, `Pos + Norm * Puffiness` no vertex
shader) e a caixa "Toggle Spinning".

| Direct3D 11 / DXUT | ZPrisma |
|---|---|
| `CModelViewerCamera` (`SetViewParams`, `SetProjParams`, `SetWindow`, `SetButtonMasks`, `FrameMove`) | `ModelViewerCamera` em `Camera.cs` |
| `CDXUTSlider` | `Slider` em `Controls.cs` |
| `CDXUTCheckBox` | `CheckBox` em `Controls.cs` |
| `g_World = XMMatrixRotationX(-pi/2) * (spin ? RotationY(60 t) : RotationY(pi))` | igual, com `DxMath` |

## Tutorial 11: efeitos (FX) e a onda

O original usa um ficheiro `.fx` (Effects11) com três buffers de constantes: `cbConstant` (a luz), `cbChangesEveryFrame`
(mundo, vista, projeção e `Time`) e `cbUserChanges` (`Waviness`). O vertex shader ondula o modelo em x com
`Pos.x += sin(Pos.y * 0.1 + Time) * Waviness`. O plano distante é 5000 e o teste de profundidade é `LESS_EQUAL`.

| Effects11 | ZPrisma |
|---|---|
| `ID3DX11Effect`, `GetTechniqueByName`, `Apply` | o pipeline (`zp_pipeline_make`); a técnica só traz os estados que nomeia |
| `GetVariableByName(...)->SetMatrix/SetFloat` | `zp_buffer_update_f32` nos três buffers (um por `cbuffer`) |
| `cbuffer cbUserChanges { float Waviness; }` | buffer próprio, `Waviness` mais 12 bytes de enchimento |

## Tutorial 12: mapa de ambiente

Tutorial 11 sem o controlo de ondulação (o original nunca escreve `Time` nem `Waviness`, ficam a 0) mais uma textura em cubo
(`Lobby/LobbyCube.dds`, DXT1 256x256, 6 faces) refletida no modelo: `reflect(normalNaVista, (0, 0, -1))`.

| Direct3D 11 / DXUT | ZPrisma |
|---|---|
| `TextureCube` + `samplerLinearClamp` | `samplerCube` em `set = 1, binding = 1` + `zp_sampler_create(..., CLAMP, CLAMP, CLAMP, ...)` (o `samLinearClamp` do `.fx` só define U e V, e o resto do estado por defeito do D3D11 é `CLAMP`) |
| `DXUTCreateShaderResourceViewFromFile` (cubo) | `Dds.Load` (6 camadas com `zp_texture_update`, uma por face) |

## Tutorial 13: geometry shader

Um geometry shader transforma cada triângulo numa pirâmide (12 vértices de saída) e afasta-a segundo `Explode`.

| Direct3D 11 | ZPrisma |
|---|---|
| `GSSetShader`, `SetGeometryShader(CompileShader(gs_4_0, GS()))` | `zp_pipeline_geometry(shader)`; ficheiro `Tutorial13.geom` com `triangle_strip`, `max_vertices = 12` |

O backend Direct3D 12 do prisma ainda não implementa o estágio de geometry shader (é uma lacuna em aberto do prisma; o Direct3D 12 em si suporta-o). O script pergunta `zp_caps_geometry_shaders()` logo a seguir ao
`zp_open` (não olha para o nome do driver): se for falso, escreve uma linha `SKIP: ...`, fecha e sai com 0, **sem imagem** (o `compare.py` só aceita a falta de imagem quando vê a linha `SKIP:`; qualquer outra saída sem imagem é uma falha). No `gl`
e no `vulkan` corre.

## Tutorial 14: estados de blend, rasterizador e depth-stencil

O Tutorial 14 desenha o modelo, um quadrado com `MarbleClouds.dds` (DXT5; escala 150x150, cinco modos de blend) e um quadrado
a ecrã inteiro com `NormTest.dds` (float32, FourCC 116) só onde o stencil é diferente de 0. Os 330 pipelines (6 rasterizadores x 9 depth-stencil x (1 da cena e 5 do quadrado), mais 6 do quadrado com stencil) são todos construídos no início, fora de qualquer passe. A aplicação escolhe 6 rasterizadores
(cull nenhum/frente/trás x sólido/linhas) e 9 depth-stencil (profundidade desligada/`LESS`/`GREATER` x stencil desligado/
incremento ao falhar a profundidade/incremento ao passar). Os estados de blend e os do `RenderWithStencil` vêm das
técnicas do `.fx`.

| Direct3D 11 / Effects11 | ZPrisma |
|---|---|
| `RSSetState(g_pRasterStates[i])` | `zp_pipeline_raster(cull, ZP_FRONT_CW, wireframe)` num pipeline por modo |
| `OMSetDepthStencilState(state, 0)` | `zp_pipeline_depth` + `zp_pipeline_stencil` + `zp_set_stencil_reference(0)` |
| `STENCIL_OP_INCR` | `ZP_STENCIL_INCREMENT_CLAMP` |
| `BlendState SrcAlphaBlendingAdd ...` (as quatro técnicas) | `zp_pipeline_blend(0, true, SRC_ALPHA ou SRC_COLOR, ONE, ADD ou SUBTRACT, ZERO, ZERO, ADD, 0xF)` |
| `RenderWithStencilState` | `zp_pipeline_stencil(true, NOT_EQUAL, ZERO, KEEP, KEEP, 0xFF, 0x00)`, profundidade desligada |
| `technique11 RenderScene / RenderQuad* / RenderWithStencil` | um pipeline por combinação, criado quando é preciso e guardado numa tabela |

Os pipelines usam o rasterizador e o depth-stencil do modo escolhido pelo utilizador; só o `RenderWithStencil` traz o
seu (a técnica do `.fx` sobrepõe-se ao da aplicação, tal como no original). `Puffiness` (declarada na aplicação) não
existe no `.fx`, por isso não tem efeito, como no original. Os modos de linhas precisam de `zp_caps_wireframe()`: sem
essa capacidade só há os três primeiros modos de rasterizador (um pedido de modo 3 a 5 imprime uma linha `SKIP:` e sai com 0, sem imagem).

## Controlos (DXUT) e argumentos

Cada controlo do DXUT tem uma tecla **e** um argumento da linha de comandos com o valor por defeito do original. Em
cada alteração, o programa escreve o valor atual. Nas imagens sem janela (`frames N`) usa-se o argumento.

| Tutorial | Controlo do original | Tecla | Argumento (por defeito) |
|---|---|---|---|
| 10 | barra "Puffiness" (0 a 20) | setas (Esquerda/Baixo -0.01, Direita/Cima +0.01), PgDn/PgUp -/+ 2.00, Home/End mín./máx. | `puffiness V` (0) |
| 10 a 14 | caixa "Toggle Spinning" | Espaço | `spin 0\|1` (1) |
| 11 | barra "Waviness" (0 a 20) | as mesmas da barra | `waviness V` (0) |
| 13 | barra "Explode Amount" (0 a 20) | as mesmas da barra | `explode V` (0) |
| 14 | lista "(Q)uad Render Mode" (5) | Q (avança e volta ao início) | `quad 0-4` (0) |
| 14 | lista "Scene (R)asterizer Mode" (6) | R | `raster 0-5` (0) |
| 14 | lista "Scene Depth/(S)tencil Mode" (9) | S | `depthstencil 0-8` (0) |
| 10 a 14 | `CModelViewerCamera` | roda do rato aproxima/afasta; botão do meio roda a vista; `CAM_RESET` volta à vista inicial: Home nos Tutoriais 12 e 14 (a tecla do original), Backspace nos 10, 11 e 13 (Home é da barra) | sem janela, fica a vista inicial |

A barra do DXUT vai de 0 a 2000 e o valor é `posição * 0.01`; as teclas de repetição (meio segundo e depois 30 vezes por
segundo) são as do Windows. A caixa muda quando se solta o Espaço. O botão esquerdo do rato roda o arcball do mundo, que
os tutoriais nunca usam; nós não o ligamos. O Tutorial 12 só tem a caixa "Toggle Spinning". No original, o Home da barra só actua se ela tiver o foco; aqui o controlo tem sempre o foco, por isso nos tutoriais com barra o `CAM_RESET` passa para Backspace.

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
| 8 | 149 e 1355 | 149 e 1347 | 1 e 8 |
| 9 | 177 e 1014 | 194 e 1015 | 194 e 13 |
| 10 | 176 e 948 | 195 e 972 | 195 e 27 |
| 11 | 177 e 917 | 177 e 917 | 0 e 0 |
| 12 | 147 e 4990 | 147 e 4987 | 5 e 14 |
| 13 | 168 e 984 | sem imagem | sem imagem |
| 14 | 177 e 1145 | 177 e 1144 | 1 e 1 |

(maior desvio e pixels diferentes.) Nos Tutoriais 1 a 7 a diferença máxima é de uma unidade num canal: arredondamento
da interpolação, ou do filtro de textura no Tutorial 7. Nos 8 a 14 os pixels diferem em quase todos por 1 a 3 unidades
(filtro de textura e arredondamento); os desvios grandes são meia dúzia de pixels de contorno do modelo ou do cubo, onde
um lado cobre o pixel e o outro não. Nós confirmámos isto nos pares gl / vulkan dos Tutoriais 8 a 14: com desvio acima de 12 ficam
entre 1 (Tutorial 8) e 9 (Tutorial 14) pixels por imagem, nos Tutoriais 8, 9, 12 e 14 que contámos. O par vulkan / d3d12 do Tutorial 10 tem 27 pixels com desvio
grande, numa faixa estreita do corpo do modelo, e não os analisámos mais. O Tutorial 13 não corre no d3d12 (ver acima), por isso só tem o par
gl / vulkan.

Também comparámos com valores diferentes do defeito: `puffiness 10 spin 0` (Tutorial 10) dá uma imagem diferente
da por defeito nos três backends, e `waviness 5` e `explode 5` (Tutoriais 11 e 13) mudam o modelo como no original.
No Tutorial 14 vimos quatro modos no gl. Linhas com `SrcAlphaAdd` desenha o contorno do modelo e do quadrado.
`DepthLess/StencilIncOnPass` com cull atrás mostra o `NormTest` só onde o modelo e o quadrado escreveram stencil.
`DepthGreater/StencilIncOnPass` dá o ecrã vazio: o buffer de profundidade foi limpo a 1.0 e nada passa `GREATER`, nem o
quadrado, nem o stencil. `DepthOff/StencilIncOnFail` não incrementa nada (sem teste de profundidade não há falha) e dá a
mesma imagem do modo 0. É o que o código original faz. Comparámos entre backends `depthstencil 7 raster 2` (gl difere em 1 pixel, desvio 99), `quad 1 raster 3` (350 pixels
de linhas, desvio 184), `quad 2` (3969 pixels, desvio 177) e `quad 3` (1155 pixels, desvio 177); nos quatro, vulkan e d3d12
dão imagens iguais salvo 0 a 1 pixel. Isto mostra que o buffer de profundidade da janela traz stencil nos três backends.

## 6. Diferenças em relação aos originais

* Os shaders são GLSL, compilados antes para `.zps`; os originais são HLSL compilados em tempo de execução com o
  `D3DCompileFromFile`.
* O `seafloor.dds` e os outros ficheiros `.dds` são lidos por `Dds.cs` (o original usa a `DDSTextureLoader`). O `Dds.cs`
  converte no CPU o `B8G8R8X8` e o `B8G8R8A8` para RGBA8, e recusa volumes e formatos que a capacidade do backend não
  permite (BC sem `zp_caps_texture_bc`, float32 sem `zp_caps_float_linear_filtering`).
* O `SdkMesh.cs` só faz o que o `tiny.sdkmesh` precisa: uma malha, buffers de vértices e índices, subconjuntos e
  materiais com a textura difusa. Não faz quadros, animação nem `RenderMesh`.
* O `Camera.cs` só tem o que os tutoriais usam: o botão do meio roda a vista, a roda aproxima, e o resto (arcball do
  mundo, velocidades do teclado e do comando) está parado. Sem janela fica a vista inicial.
* Os controlos do DXUT (barras, caixas, listas) não têm desenho: não há texto nem widgets na janela. Cada um é uma tecla
  mais um argumento, e o valor atual é escrito no terminal.
* No Tutorial 13 o d3d12 não corre: o backend Direct3D 12 do prisma ainda não implementa o geometry shader (o Direct3D 12 em si suporta-o).
* A captura original do SDK só existe para o Tutorial 7; os Tutoriais 8 a 14 estão descritos a partir do código.
* Não tratamos o redimensionamento da janela, tal como o original (a janela dele também não se redimensiona).
* O tempo vem de `zp_time`, que conta desde que o dispositivo abre (o original conta desde o primeiro
  `GetTickCount64`). `time T` fixa-o.
* `Present(0, 0)`: nós não desligamos a sincronização vertical; para isso, `zp_set_vsync(false, false)`.
* O modo sem janela (`frames N` e o `compare.py`) só existe no Linux por enquanto. No Windows os tutoriais correm numa janela, e isso ainda não foi verificado: só o Linux foi.
