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
  compute/                     os quatro exemplos de compute: BasicCompute11, ComputeShaderSort11, NBodyGravityCS11, FluidCS11
  media/seafloor.dds           a textura do Tutorial 7
  media/misc/                  seafloor.dds (DXT1, Tutorial 8), MarbleClouds.dds e NormTest.dds (Tutorial 14), Particle.dds (NBodyGravityCS11)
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
sh tutorials/dx11/tools/run.sh <BasicCompute11|ComputeShaderSort11|NBodyGravityCS11|FluidCS11> <gl|vulkan|d3d12> [argumentos]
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

O script pergunta `zp_caps_geometry_shaders()` logo a seguir ao `zp_open` (não olha para o nome do driver): se for falso,
escreve uma linha `SKIP: ...`, fecha e sai com 0, **sem imagem** (o `compare.py` só aceita a falta de imagem quando vê a
linha `SKIP:`; qualquer outra saída sem imagem é uma falha). Os três backends (`gl`, `vulkan` e `d3d12`) têm o estágio de
geometry shader e o tutorial corre em todos.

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

## Compute

Os quatro exemplos de compute do DirectX SDK (Direct3D 11) estão em `compute/`, cada um numa pasta com o `.cs` e os shaders
(`shaders/*.comp`, mais `.vert`, `.geom` e `.frag` nos dois que desenham). Correm com o mesmo `run.sh` (o primeiro argumento
é o nome do exemplo) e o `build_shaders.sh` já os compila. O `BasicCompute11` e o `ComputeShaderSort11` são de consola, como os
originais: calculam, lêem o resultado de volta, verificam no CPU e escrevem as mesmas linhas que o original
(`succeeded`/`failure`, `Comparison Succeeded`/`FAILED`), mais uma linha final `PASS: ...` ou `FAIL: ...` (código de saída 1 se
falhar). O `NBodyGravityCS11` e o `FluidCS11` são simulações que desenham as partículas com um geometry shader.

```
sh docs/notes/d3d12/run-d3d12.sh sh tutorials/dx11/tools/run.sh BasicCompute11 vulkan raw
sh docs/notes/d3d12/run-d3d12.sh sh tutorials/dx11/tools/run.sh FluidCS11 d3d12 frames 300 time 0.005 mode grid --shot /pasta/fluid.png
```

Coisas que valem para os quatro, e que o prisma exige de forma diferente do Direct3D 11:

| Direct3D 11 | ZPrisma |
|---|---|
| `D3D11CreateDevice` sem janela (exemplos de consola) | `zp_set_headless(true)` e `zp_open` |
| `CreateBuffer` com `D3D11_BIND_UNORDERED_ACCESS \| D3D11_BIND_SHADER_RESOURCE` (estruturado ou raw), `CreateShaderResourceView`, `CreateUnorderedAccessView` | `zp_buffer_create(ZP_BUFFER_STORAGE, ...)` e `zp_buffer_update_i32/f32`; **um buffer, sem vistas**: o mesmo buffer é lido ou escrito conforme o shader o declare `readonly` ou não |
| `CSSetShader`, `CreateComputeShader` | `zp_compute_pipeline_begin(shader)`, `zp_compute_pipeline_make`, `zp_bind_pipeline` |
| `CSSetShaderResources(t)`, `CSSetUnorderedAccessViews(u)` | `zp_bind_storage_buffer(binding, buffer, 0, tamanho)` |
| `CSSetConstantBuffers(0, ...)` | `zp_bind_uniform_buffer(0, buffer, deslocamento, tamanho)` |
| `Dispatch(x, y, z)` | `zp_dispatch(x, y, z)` dentro de `zp_compute_begin` / `zp_compute_end` |
| `CopyResource` | `zp_copy_buffer`, **fora** do passe de compute |
| `CopyResource` para um buffer `STAGING` e `Map(D3D11_MAP_READ)` | `zp_read_buffer_i32` / `zp_read_buffer_f32` depois de `zp_present` |
| `UpdateSubresource` entre dois `Dispatch` | **não há**: ver o `ComputeShaderSort11` |

Regras e escolhas que se repetem nos shaders (`.comp`):

* **Onde ficam os recursos.** O GLSL do prisma põe os buffers de constantes no `set = 0`, as texturas no `set = 1` e os
  buffers de armazenamento (SSBO) no `set = 2`; o `binding` é o número que passamos às funções `zp_bind_...`. No HLSL os SRV
  (`t0`, `t1`, ...) e os UAV (`u0`) têm numeração própria; no GLSL é uma só. Nós mantivemos os números dos `t` e pusemos o
  UAV a seguir: `BasicCompute11` 0 e 1 lidos, 2 escrito; `ComputeShaderSort11` e `NBodyGravityCS11` idem (`Input` 0 e `Data`
  1; `oldPosVelo` 0 e `newPosVelo` 1); `FluidCS11` tem `t0` a `t4` nos bindings 0 a 4 e todos os `u0` no binding 5.
* **`StructuredBuffer<T>` e `RWStructuredBuffer<T>`** passam a `buffer { T nome[]; }` com `std430`; a struct tem o mesmo tamanho
  (`BufType` 8 bytes, `PosVelo` 32, `Particle` 16, `ParticleForces` 8, `uint2` 8). `readonly` e `writeonly` dizem ao prisma se o
  buffer é só de leitura (o `shaderpack.py` regista-o no `.zps`).
* **`ByteAddressBuffer`/`RWByteAddressBuffer`** (os buffers raw) passam a `buffer { uint nome[]; }`: `Load(i * 8)` é
  `nome[i * 2]`, e `asfloat`/`asint`/`asuint` são `uintBitsToFloat`, `int(...)`, `floatBitsToUint`.
* **`groupshared`** passa a `shared`. **`GroupMemoryBarrierWithGroupSync()`** passa a `memoryBarrierShared(); barrier();` (o
  HLSL garante a visibilidade da memória partilhada e o GLSL pede-a à parte).
* **`SV_DispatchThreadID`, `SV_GroupThreadID`, `SV_GroupIndex`** são `gl_GlobalInvocationID`, `gl_LocalInvocationID`,
  `gl_LocalInvocationIndex`; `[numthreads(x, y, z)]` é `layout(local_size_x = x, ...) in;`.
* **Entre dois `Dispatch` do mesmo passe** o prisma põe as barreiras de memória (no GL um `glMemoryBarrier` completo), como o
  D3D11 faz sozinho entre dois `Dispatch` que partilham um UAV.
* **Contas de inteiros**: `dot(uint2, uint2)` (que só o HLSL aceita) escreve-se com as multiplicações e somas, e a ordem das
  contas em vírgula flutuante é a do HLSL.

Os tempos de GPU que os exemplos escrevem (`GPU time ...`) vêm de uma consulta `zp_query_create(ZP_QUERY_TIME)` à volta dos
passes de compute. **Os originais não medem nada**: é um acrescento nosso, e só aparece quando o backend tem
`zp_caps_timer_queries()`.

### BasicCompute11

Soma dois arrays de 1024 elementos `{ int i; float f; }` no GPU (`[numthreads(1, 1, 1)]`, `Dispatch(1024, 1, 1)`) e confere o
resultado no CPU, elemento a elemento. É o menor programa de compute: três buffers, um shader, um dispatch e uma leitura.

| Direct3D 11 | ZPrisma |
|---|---|
| `D3DX11CompileFromFile` com `USE_STRUCTURED_BUFFERS` | `BasicCompute11.comp` (estruturado, por defeito) ou `BasicCompute11Raw.comp` (argumento `raw`) |
| `CreateStructuredBuffer` / `CreateRawBuffer` (`NUM_ELEMENTS * 8` bytes) | `zp_buffer_create(ZP_BUFFER_STORAGE, ..., 8192)` nos dois casos |
| `CreateBufferSRV` ×2, `CreateBufferUAV` | `zp_bind_storage_buffer(0, ...)`, `(1, ...)`, `(2, ...)` |
| `RunComputeShader` (`CSSetShader`, `Dispatch(1024, 1, 1)`) | `zp_compute_begin`, `zp_bind_pipeline`, `zp_dispatch(1024, 1, 1)`, `zp_compute_end` |
| `CreateAndCopyToDebugBuf`, `Map(D3D11_MAP_READ)` | `zp_read_buffer_i32` |

Argumentos: `raw` (o original sem `USE_STRUCTURED_BUFFERS`: `ByteAddressBuffer`), `double` (o `TEST_DOUBLE`). O `double` escreve
`SKIP:` e sai com 0 em todos os backends: o prisma não tem uma capacidade para a precisão dupla nos shaders (a estrutura `Caps`
não tem esse campo), por isso não temos como perguntar se o dispositivo a tem.

HLSL para GLSL: `StructuredBuffer<BufType>` é `readonly buffer { BufType Buffer0[]; }`; na versão raw o `Buffer0.Load(DTid.x*8)` é
`Buffer0[DTid * 2u]` (índice em palavras de 32 bits).

### ComputeShaderSort11

Ordena 512 x 512 = 262144 inteiros de 32 bits no GPU com uma ordenação bitónica por blocos de 512 (`BitonicSort`) e transposições
de matriz de 16 x 16 (`MatrixTranspose`) para os níveis maiores que o bloco, e compara com `std::sort` no CPU. Os dados vêm de
`rand() * rand() + rand()`.

| Direct3D 11 | ZPrisma |
|---|---|
| dois `CreateComputeShader` (`BitonicSort`, `MatrixTranspose`) | dois `.comp` e dois pipelines de compute |
| `g_pBuffer1`, `g_pBuffer2` (estruturados, 1 MiB) com SRV e UAV | dois buffers de armazenamento; o `Input` do `MatrixTranspose` é o binding 0 e o `Data` dos dois shaders é o binding 1 |
| `UpdateSubresource(g_pBuffer1, ...)` com os dados | `zp_buffer_update_i32` |
| `SetConstants` = `UpdateSubresource(g_pCB, ...)` + `CSSetConstantBuffers` antes de cada dispatch | **um só** buffer de constantes com os 27 conjuntos (`iLevel`, `iLevelMask`, `iWidth`, `iHeight`), um por cada vez que o original chama `SetConstants`, cada um num deslocamento múltiplo de `zp_caps_uniform_buffer_offset_alignment()`; antes de cada dispatch, `zp_bind_uniform_buffer(0, cb, deslocamento, 16)` |
| `CopyResource` para o buffer `STAGING`, `Map`, `memcpy` | `zp_read_buffer_i32` |
| `std::sort` | `Array.Sort` |

O original muda as constantes **entre** dispatches (`UpdateSubresource`), o que no prisma não se pode fazer dentro de um passe
(os buffers só se escrevem fora dos passes). Em vez de um passe por dispatch, escrevemos os conjuntos todos antes e o passe usa
um deslocamento diferente em cada dispatch. A ordem de dispatches (45) é a do original: níveis 2 a 512 em linhas; depois, para
cada nível de 1024 a 262144: transpor buffer 1 para 2, ordenar, transpor 2 para 1, ordenar.

Os números aleatórios: o original faz `srand(GetTickCount())`, por isso nunca repete. Nós portámos o `rand()` do MSVC
(`seed = seed * 214013 + 2531011`, resultado `(seed >> 16) & 0x7fff`) e o `srand` usa o argumento `seed N` (por defeito 1), de
modo que os dados são sempre os mesmos. A ordem em que se avaliam as três chamadas de `rand() * rand() + rand()` é escolha
nossa (o C++ não a fixa); não tem importância para a conta, porque `a * b + c` não depende dela, só dos três valores sorteados.

HLSL para GLSL: `groupshared uint shared_data[512]` é `shared uint shared_data[512]`; a condição
`(shared_data[GI & ~j] <= shared_data[GI | j]) == (bool)(g_iLevelMask & DTid.x)` ficou igual; o `MatrixTranspose` escreve
`Data[XY.y * g_iHeight + XY.x]` com `XY = DTid.yx - GTid.yx + GTid.xy`, tal e qual.

### NBodyGravityCS11

10000 corpos, atração gravítica de todos contra todos (N^2) em blocos de 128 com memória partilhada, passo fixo `0.1` e
amortecimento 1, como no original. O desenho é uma nuvem de pontos: o vertex shader lê a posição do buffer de armazenamento
(`SV_VERTEXID`), o **geometry shader** (`maxvertexcount(4)`) transforma cada ponto num quadrado virado para a câmara, e o pixel
shader multiplica a textura `Particle.dds` pela cor; mistura aditiva (`SRC_ALPHA`, `ONE`), sem profundidade.
O original cria a vista da textura com `D3DX11CreateShaderResourceViewFromFile` sem informação de carregamento, o que gera a cadeia
completa de mips, e o sampler é `MIN_MAG_MIP_LINEAR`; nós criamos a textura com todos os níveis e chamamos
`zp_texture_generate_mipmaps` depois de carregar (`Dds.LoadWithMips`).

| Direct3D 11 | ZPrisma |
|---|---|
| dois buffers `PARTICLE` (`float4 pos; float4 velo`, 32 bytes) com SRV e UAV, trocados a cada passo (`SWAP`) | dois buffers de armazenamento; trocamos os handles; `oldPosVelo` é o binding 0 e `newPosVelo` o 1 |
| `g_pParticleBuffer` (10000 `float4` de cor, `COLOR`) e o input layout | buffer de vértices de 160 KB, `zp_pipeline_vertex_buffer(0, 16, ...)` e `zp_pipeline_attribute(0, ZP_VERTEX_FLOAT4, 0, 0)` |
| `CB_CS` (`param[4]`, `paramf[4]`) com `Map` | `zp_buffer_update_i32` num buffer de constantes dinâmico (32 bytes) |
| `CB_GS` (`mWorldViewProj`, `mInvView`) | buffer de constantes de 128 bytes ligado ao slot 0 (lido pelo geometry shader) |
| `GSSetShader` | `zp_pipeline_geometry(shader)` |
| `IASetPrimitiveTopology(POINTLIST)` e `Draw(MAX_PARTICLES, 0)` | `zp_pipeline_topology(ZP_TOPOLOGY_POINTS)` e `zp_draw(10000, 0, 1, 0)` |
| `VSSetShaderResources(0, ...)` (o SRV das posições) | `zp_bind_storage_buffer(0, ...)` no passe de desenho (precisa de `zp_caps_storage_buffers_in_graphics()`) |
| `OMSetBlendState` (`SRC_ALPHA`, `ONE`, alfa `ZERO`) | `zp_pipeline_blend(0, true, SRC_ALPHA, ONE, ADD, ZERO, ZERO, ADD, 0xF)` |
| `OMSetDepthStencilState` com a profundidade desligada | `zp_pipeline_depth(false, false, ...)` |
| câmara `CModelViewerCamera`: olho `(-800, 1600, -1200)`, ponto `(0, 0, 0)`, `SetProjParams(pi/4, ..., 10, 500000)`, `SetButtonMasks(0, MOUSE_WHEEL, LEFT\|MIDDLE\|RIGHT)` | `ModelViewerCamera` (`Camera.cs`) com os mesmos números |
| `D3DXMatrixMultiply(&WorldViewProj, &mView, &mProj)`, `D3DXMatrixInverse` | `DxMath.XMMatrixMultiply(mView, mProj)`, `DxMath.XMMatrixInverse(mView)` |

HLSL para GLSL, o que merece nota:

* O `cb0` do geometry shader é `row_major float4x4` e o CPU manda as matrizes **sem transpor**, como o original. No GLSL isso
  é `layout(std140, row_major) uniform`, e `mul(v, M)` fica `v * M`, `mul(position, (float3x3)g_mInvView)` fica
  `position * mat3(g_mInvView)`.
* O vertex shader devolve a posição como `POSITION` (não é `SV_Position`): no GLSL é um `out vec3` que o geometry shader lê em
  `gPos[0]`, e não o `gl_Position`.
* As constantes `static float` (`softeningSquared`, `g_fG`, `g_fParticleMass`) passam a `const float` com as mesmas contas.
  O compilador de GLSL dobra-as como entender, pelo que o último bit pode diferir do FXC.
* **Leituras fora do buffer.** O CS lê `oldPosVelo[tile * 128 + GI]` até ao índice 10111 (79 blocos de 128), mas o buffer só
  tem 10000 elementos; o HLSL devolve 0 nessas leituras ("out of bound reads always return 0 in CS", diz o original) e o GLSL
  não garante nada. Nós alocamos os dois buffers com `79 * 128 = 10112` elementos, os últimos 112 a zero, e o shader fica igual
  ao original (o `tooManyParticles` desconta justamente esses fantasmas). É a única diferença de tamanho em relação ao original.

Números aleatórios: `RPercent()` usa `rand() % 10000`, e o original faz `srand(GetTickCount())`; usamos o `rand()` do MSVC e o
argumento `seed N` (por defeito 1), como no `ComputeShaderSort11`. A inicialização é a "Disk Galaxy Formation" (`#if 1`) do original: dois grupos de 5000 em
`(±200, 0, 0)`, velocidade `(0, 0, ∓20)`, raio 400. Os pontos da terceira opção (`#else`, três grupos) não os portámos.

Controlos: `R` repõe as partículas (o botão "Reset particles" do original; ele usa a tecla F2, que é também a do botão "Change
device"). Ao repor, continuamos a mesma sequência aleatória (o original volta a semear com `GetTickCount()`), por isso cada
reposição dá uma galáxia diferente da anterior mas sempre a mesma sequência para um dado `seed`. O rato (qualquer botão) roda a vista, a roda aproxima, `Home` volta à vista inicial. Não há botões, texto nem
estatísticas no ecrã. Em modo sem janela: `frames N` faz N passos de simulação com o desenho no fim de cada um, `time T` é aceite e
ignorado (o passo de 0,1 é fixo, como no original), `dump ficheiro.bin` grava o buffer de partículas (10000 x 8 `float`) e
a linha `CHECKSUM:` imprime o hash FNV-1a dele.

### FluidCS11

Hidrodinâmica de partículas suavizadas (SPH, Müller 2003) em 2D com 8K a 64K partículas. Cada passo calcula, com compute
shaders, a densidade e as forças (pressão e viscosidade) de cada partícula, soma gravidade e as paredes, e integra. Há as três
variantes do original: **Simple** (N^2), **Shared** (N^2 com memória partilhada) e **Grid + Sort** (grelha de células do tamanho do
raio de suavização, ordenação bitónica das partículas por célula, índices de início e fim por célula, partículas reordenadas;
só se visitam as 9 células vizinhas). O desenho é uma partícula por ponto, com o geometry shader a fazer o quadrado, e a cor
mostra a densidade (arco-íris entre 1000 e 2000).

| Direct3D 11 | ZPrisma |
|---|---|
| `CreateStructuredBuffer<T>` com SRV e UAV (7 buffers: `Particles`, `Sorted`, `Forces`, `Density`, `Grid`, `GridPingPong`, `GridIndices`) | 7 buffers de armazenamento, limpos com `zp_fill_buffer` (o D3D11 põe-nos a zero) |
| as 13 `CreateComputeShader` (11 do `FluidCS11.hlsl`, 2 do `ComputeShaderSort11.hlsl`) | 13 `.comp` (um por ponto de entrada) e 13 pipelines; o `BitonicSort.comp` e o `MatrixTranspose.comp` são cópias dos do `ComputeShaderSort11` (o original também tem a sua cópia do `.hlsl`) |
| `CBSimulationConstants` (144 bytes) com `UpdateSubresource` | buffer de constantes dinâmico de 144 bytes, `zp_buffer_update_i32` antes do passe |
| `SortCB` com `UpdateSubresource` entre dispatches (`GPUSort`) | um buffer só com todos os conjuntos de constantes da ordenação, com deslocamentos, como no `ComputeShaderSort11` |
| `SimulateFluid_Simple`/`_Shared`: densidade, força, `CopyResource(Sorted, Particles)`, integração | dois passes de compute com um `zp_copy_buffer` entre eles |
| `SimulateFluid_Grid`: `BuildGridCS`, `GPUSort`, `ClearGridIndicesCS`, `BuildGridIndicesCS`, `RearrangeParticlesCS`, densidade, força, integração | um só passe de compute com 7 dispatches mais os da ordenação (25 com 8K, 29 com 16K, 37 com 64K), pela mesma ordem |
| `RenderFluid`: `XMMatrixTranslation`, `XMMatrixOrthographicLH(w, h, 0, 1)`, `Draw(N, 0)` com `POINTLIST` e sem buffer de vértices | `DxMath.XMMatrixOrthographicLH` (acrescentado ao `DxMath.cs`), `zp_pipeline_topology(ZP_TOPOLOGY_POINTS)`, `zp_draw(N, 0, 1, 0)` |
| estado de profundidade por defeito do D3D11 (teste `LESS`, escrita ligada) | `zp_pipeline_depth(true, true, ZP_COMPARE_LESS)` |
| `ClearRenderTargetView(0.05, 0.05, 0.05, 0)` | a cor de limpeza de `SrgbTarget.BeginPass` |
| combo "8K ... 64K Particles", combo "Gravity ...", botões de rádio "Simple N^2" / "Shared Memory N^2" / "Grid + Sort", botão "Reset Particles" | argumentos `particles`, `gravity`, `mode` e as teclas `N`, `G`, `M`, `R` |

* A grelha usa a chave `y * 256 + x` (8 bits cada) e o par chave-valor `(y << 24) | (x << 16) | id` de 32 bits: por isso o
  original limita-se a 64K partículas e a uma grelha de 256 x 256.
* **Passo de tempo.** O original usa `min(0.005, fElapsedTime)`. Com janela, `fElapsedTime` é o tempo real entre
  imagens; sem janela, é o argumento `time T` (por defeito 1/60 s), e o `min` faz com que o passo seja sempre 0,005.
* **Constantes.** `fDensityCoef`, `fGradPressureCoef` e `fLapViscosityCoef` usam `pow(g_fSmoothlen, 9)` e `pow(..., 6)`: no
  C++11 `pow(float, int)` é `pow(double, double)`, e nós fazemos as contas como ele (a divisão final em `double`, guardada em
  `float`). Um compilador antigo (Visual C++ 2010) fazia-as em `float` e o último bit de três constantes pode diferir.
* O HLSL tem `pow(density / g_fRestDensity, 3)`; escrevemos `pow(x, 3.0)`. Testámos se a diferença do d3d12 ao primeiro passo vem daqui (o FXC expande `pow(x, 3)` para `x * x * x`): trocámos o `pow` por `x * x * x`
  em `ForceCS_Grid.comp` e repetimos `--drift 1,10` no d3d12 contra o vulkan; os números não mudaram (40468 de 65536 `float` iguais ao bit
  ao passo 1 com desvio 3,3e-8; 33071 ao passo 10 com 0,009), e o gl e o vulkan continuam iguais ao bit. Por isso a causa é outra (não investigada)
  e o `pow` fica como no HLSL.
* Controlos: `R` repõe, `N` passa ao número de partículas seguinte, `G` à gravidade seguinte, `M` ao modo seguinte; o valor atual
  escreve-se no terminal. Em modo sem janela: `frames N` faz N passos, `time T` é o passo, `dump ficheiro.bin` grava o buffer
  `Particles` (`float2` posição e `float2` velocidade por partícula) e escreve o `CHECKSUM:`.

### Resultados (compute)

`compare.py` corre cada exemplo nos três backends (`--tutorials BasicCompute11,ComputeShaderSort11,NBodyGravityCS11,FluidCS11`;
`--sim-frames` e `--sim-time` escolhem os passos das simulações; `--drift 1,2,3,5,10,...` compara o buffer de partículas
depois de cada número de passos). Medimos numa AMD Radeon Lucienne (integrada), com o Mesa no gl e no vulkan e o vkd3d-proton no d3d12:

| Exemplo | gl | vulkan | d3d12 |
|---|---|---|---|
| BasicCompute11 (estruturado e `raw`) | PASS | PASS | PASS |
| BasicCompute11 `double` | SKIP | SKIP | SKIP |
| ComputeShaderSort11 | PASS | PASS | PASS |
| NBodyGravityCS11, 100 passos, desenho | corre | corre | corre |
| FluidCS11, 100 e 300 passos, desenho, os três modos | corre | corre | corre |

Tempos de GPU (consulta `ZP_QUERY_TIME`; acrescento nosso, o original não mede):

| Exemplo | gl | vulkan | d3d12 |
|---|---|---|---|
| BasicCompute11, 1 dispatch de 1024 grupos | 0,017 ms | 0,021 ms | 0,008 ms |
| ComputeShaderSort11, 45 dispatches | 16,2 ms | 18,3 ms | 18,1 ms |
| NBodyGravityCS11, um passo (média de 100) | 4,2 ms | 3,6 ms | 5,1 ms |
| FluidCS11, Grid + Sort, 16K, um passo (média de 200) | 0,34 ms | 0,74 ms | 0,79 ms |
| FluidCS11, Simple N^2, 16K (média de 20) | 16,6 ms | 15,1 ms | 14,2 ms |
| FluidCS11, Shared N^2, 16K (média de 20) | 15,5 ms | 16,6 ms | 12,3 ms |
| NBodyGravityCS11, desenho (média de 300) | 0,36 ms | 0,38 ms | 0,56 ms |
| FluidCS11, desenho, 16K (média de 300) | 0,45 a 0,49 ms | 0,43 a 0,53 ms | 0,59 ms |

Imagens do `NBodyGravityCS11` e do `FluidCS11` (800x600 e 1024x768) comparadas entre os backends: as imagens dos três mostram a mesma
simulação, mas os pixels diferem muito, porque as simulações são caóticas e as contas em vírgula flutuante não dão os mesmos
bits (ver a seguir). Nos 100 passos: NBody gl / vulkan 46822 pixels, gl / d3d12 45538, vulkan / d3d12 37044; Fluid gl / vulkan 89
(só o arredondamento do desenho: o buffer é idêntico), gl / d3d12 5281.

**Deriva do buffer de partículas** (`--drift`, `FluidCS11` modo `grid`, 16K, `time 0.005`; `NBodyGravityCS11`, 10000), em
números de `float` iguais ao bit, e o maior desvio absoluto:

| Passos | NBody gl / vulkan | NBody gl / d3d12 | NBody vulkan / d3d12 | Fluid gl / vulkan | Fluid gl / d3d12 |
|---|---|---|---|---|---|
| 1 | 84,8 % e 3e-5 | 84,5 % e 3e-5 | 82,5 % e 3e-5 | 100 % e 0 | 61,7 % e 3e-8 |
| 3 | 84,9 % e 2e-5 | 84,6 % e 8e-5 | 82,8 % e 7e-5 | 100 % e 0 | 56,1 % e 1e-7 |
| 10 | 84,9 % e 3,5 | 84,1 % e 3,5 | 82,5 % e 0,014 | 100 % e 0 | 50,5 % e 0,009 |
| 50 | 18,8 % e 327 | 19,0 % e 207 | 30,3 % e 534 | 100 % e 0 | 17,9 % e 0,06 |
| 100 | 12,9 % e 2087 | 12,9 % e 969 | 13,0 % e 1236 | 100 % e 0 | 5,5 % e 0,65 |

Em palavras: **o NBody não tem nenhum passo igual ao bit entre backends** (já ao primeiro passo só 85 % dos `float` coincidem,
com desvio de 3e-5 em posições da ordem de 400, ou seja, o último bit) e a diferença cresce depressa quando dois corpos passam
perto um do outro (a 10 passos, 3,5 de desvio máximo, e a 100 as posições já não se parecem). No **Fluid, gl e vulkan são
iguais ao bit em todos os passos que medimos** (1 a 300), mas o d3d12 já difere ao primeiro passo (3e-8, uns 40 % dos `float`
diferem no último bit; não investigámos a causa) e, a partir dos 10 passos, a diferença de 0,009 vem de uma
partícula que muda de célula, ou seja, de ordem no buffer ordenado, e não de uma soma.

Imagens: comparámos uma imagem de cada exemplo com a captura do SDK (`NBodyGravityCS11.jpg`, `FluidCS11.jpg`). O NBody aos
300 passos mostra três aglomerados brilhantes com poeira vermelha à volta, como na captura. O Fluid aos 300 passos mostra a
massa de fluido amarela e verde a deslizar da esquerda para a direita, com a superfície a vermelho (menos vizinhos, densidade
perto de 1000), como na captura. Não são idênticas (os dados iniciais, o tempo e a resolução são outros).

### O que não é igual ao original (compute)

* O texto, os botões e as estatísticas (`CDXUTTextHelper`, `g_HUD`, `g_SampleUI`) não se desenham; cada controlo é uma tecla e um argumento.
* `srand(GetTickCount())` passou a `seed N` (por defeito 1) no `ComputeShaderSort11` e no `NBodyGravityCS11` (o `rand()` do MSVC está portado).
* Os buffers do NBody têm 10112 elementos em vez de 10000 (ver acima).
* O `Particle.dds` tem um só mip no ficheiro; o D3DX do original gera os outros ao carregar, e nós geramos com `zp_texture_generate_mipmaps`
  (os níveis não têm de ser iguais ao bit aos do D3DX). Antes de gerar mips, entre os passos 300 e 301 o desvio médio por píxel era 11,52 e havia 62401 píxeis com diferença acima de 32; depois, 10,64 e 58434
  (o grosso é movimento real, o passo é 0,1). A imagem dos 300 passos muda em 131244 píxeis, com diferença máxima de 133, porque os
  quadrados são pequenos e o nível de mip muda a cor de cada um.
* O `R` do NBody continua a mesma sequência aleatória (o original volta a semear com `GetTickCount()`).
* O `FluidCS11` recria os buffers (teclas `R`, `N`, `G`, `M`) antes de `zp_frame_begin`, fora do quadro: a documentação do prisma não diz que
  `destroy()` espera pelo GPU, por isso não confiamos nisso e recriamos entre quadros.
* Tempos de GPU do desenho do `NBodyGravityCS11` e do `FluidCS11` com `ZP_QUERY_TIME`: acrescento nosso.
* `TEST_DOUBLE` do `BasicCompute11` escreve `SKIP:`.
* O `UpdateSubresource` entre dispatches passou para um buffer de constantes com deslocamentos.
* O `CopyResource` do `FluidCS11` (modos Simple e Shared) parte o trabalho em dois passes de compute.
* O `NBodyGravityCS11` "Reset particles" tem a tecla `R` em vez de um botão.
* O terceiro arranjo de partículas do `NBodyGravityCS11` (`#else`) não foi portado.
* O desenho usa o alvo `RGBA8_SRGB` do `SrgbTarget` (como os Tutoriais 8 a 14); o `SrgbTarget.Create` recebe a pasta `compute/` através de `dir + "/.."`.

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
| 13 | 168 e 984 | 220 e 1016 | 220 e 34 |
| 14 | 177 e 1145 | 177 e 1144 | 1 e 1 |

(maior desvio e pixels diferentes.) Nos Tutoriais 1 a 7 a diferença máxima é de uma unidade num canal: arredondamento
da interpolação, ou do filtro de textura no Tutorial 7. Nos 8 a 14 os pixels diferem em quase todos por 1 a 3 unidades
(filtro de textura e arredondamento); os desvios grandes são meia dúzia de pixels de contorno do modelo ou do cubo, onde
um lado cobre o pixel e o outro não. Nós confirmámos isto nos pares gl / vulkan dos Tutoriais 8 a 14: com desvio acima de 12 ficam
entre 1 (Tutorial 8) e 9 (Tutorial 14) pixels por imagem, nos Tutoriais 8, 9, 12 e 14 que contámos. O par vulkan / d3d12 do Tutorial 10 tem 27 pixels com desvio
grande, numa faixa estreita do corpo do modelo, e não os analisámos mais. O par vulkan / d3d12 do Tutorial 13 tem 34 pixels diferentes, todos de contorno (desvio máximo 220); com `explode 5` são 98 pixels.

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
* A captura original do SDK só existe para o Tutorial 7; os Tutoriais 8 a 14 estão descritos a partir do código.
* Não tratamos o redimensionamento da janela, tal como o original (a janela dele também não se redimensiona).
* O tempo vem de `zp_time`, que conta desde que o dispositivo abre (o original conta desde o primeiro
  `GetTickCount64`). `time T` fixa-o.
* `Present(0, 0)`: nós não desligamos a sincronização vertical; para isso, `zp_set_vsync(false, false)`.
* O modo sem janela (`frames N` e o `compare.py`) só existe no Linux por enquanto. No Windows os tutoriais correm numa janela, e isso ainda não foi verificado: só o Linux foi.
