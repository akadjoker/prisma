# Robustez do RHI: o que falta (revisão de 2026-12-17, ramo limpar-remendos)

Referências de RHI (só leitura):
- Filament backend: `tmp/filament/filament/backend/src/{opengl,vulkan}` (sparse checkout, só o backend). Filament é a origem do RHI (ARCHITECTURE.md).
- Godot: `engines/godot/servers/rendering/rendering_device.cpp` (validação e libertação adiada por cima do driver), `drivers/vulkan/rendering_device_driver_vulkan.cpp`.
- Wicked: `engines/WickedEngine/WickedEngine/wiGraphicsDevice_Vulkan.cpp`.

Linhas referem-se a `GLDriver.cpp` (GL) e `VulkanDriver.cpp` (VK) em 2026-12-17.

## Feito
- [x] VK: `beginFrame` duas vezes sem `endFrame` presentava um frame nunca submetido; a fence ficava por sinalizar e o terceiro frame esperava para sempre (o `vulkan_driver` do ctest bloqueava). `endFrame` fecha a gravação (`framePending_`), `present` faz o `endFrame` que faltar. Ref: Godot `RenderingDevice::_end_frame/_begin_frame`.
- [x] VK: `flush()` (readBuffer/readPixels) recomeça o command buffer sem pipeline nem descritores: o dispatch/draw seguinte corria sem nada ligado. Agora marca tudo para religar.
- [x] Testes atualizados para o contrato atual (blocos uniformes declarados, 32 texturas, `beginFrame` duplo sem aviso). ctest 4/4.

## Por fazer, por gravidade

### Crash / bloqueio
1. VK: sem estado de device lost; resultados de `vkWaitForFences`/`vkQueueSubmit`/`vkQueuePresentKHR` ignorados (VK 1951, 2612, 2657). Ref: Godot `command_queue_execute_and_present`.
2. VK Android: surface criada uma vez; `SURFACE_LOST` sem recriação; `VkSurfaceCapabilitiesKHR` não inicializada e resultado ignorado (VK 758, 4687). Ref: Godot `swap_chain_resize`; Filament `VulkanPlatformSwapChainImpl.cpp`.
3. VK: `rebuildSwapchain` falha no depth e deixa imagens sem `depthView` (VK 4794). Ref: Godot `swap_chain_resize`.
4. VK: resultados de `vkAllocateCommandBuffers`, `vkCreateImageView`, `vkCreateSemaphore` sem verificação (VK 3357, 3408, 4670, 4790).
5. GL: `waitForLink` espera sem limite (GL 1634).
6. GL: nomes nulos em `PipelineDesc` (blocos, texturas) dão segfault (GL 1491, 1517, 865).
7. GL: retorno de `makeCurrent` ignorado; sem perda de contexto (`glGetGraphicsResetStatus`, `webglcontextlost`). Ref: Filament `ShaderCompilerService.cpp`.

### Corrupção / resultado errado
8. GL: uniform buffer Stream fica ligado à cópia antiga depois de `updateBuffer` (o slot guarda o id GL, não o handle) (GL 1986, 3057). Ref: Filament `GLDescriptorSet::bind`.
9. VK: `updateBuffer` não marca os descritores sujos; dentro de um compute pass o dispatch seguinte lê a versão antiga (VK 930-992).
10. VK: escritas na GPU (`updateBuffer` estático, `copyBuffer`, `fillBuffer`, compute) sem barreira antes (WAR) (VK 945, 1517, 4077). Ref: Filament `VulkanBufferProxy::loadFromCpu`.
11. VK: depth da janela partilhado pelos frames em voo sem barreira entre passes (VK 4571, 2152). Ref: Wicked `RenderPassBegin(SwapChain)`.
12. VK: 16 versões por buffer; com muitas atualizações por frame escreve em memória ainda em uso (VK 963). Ref: Wicked `AllocateGPU` (anel linear por frame).
13. VK: `vkResetQueryPool` em slot ainda em voo; timestamps sem `timestampValidBits` (VK 1883). Ref: Filament `VulkanQueryManager`.
14. VK: `recordMipmaps` usa blit LINEAR sem ver suporte do formato (VK 3571). Ref: Filament `VulkanBlitter.cpp`.
15. GL: edições de textura usam a unidade 0 e roubam a textura ligada no slot 0 (GL 3096). Ref: Filament `DUMMY_TEXTURE_BINDING`.
16. GL: alinhamento de offset de uniform não verificado; GLState fica dessincronizado se o GL recusar (GL 1979). VK já recusa.
17. GL: tamanhos dos anexos de um framebuffer não comparados (GL 2975). Ref: Filament `createRenderTargetR`.
18. GL: `glClear` em alvos inteiros (R32UInt); no WebGL falha o clear inteiro (GL 1897). Ref: Filament `clearWithRasterPipe`.
19. GL ES: `EXT_color_buffer_float` assumido quando só há half float (GL 742). Ref: Filament `isRenderTargetFormatSupported`.
20. GL WebGL: `queryResult(wait)` devolve 0 como válido; ES sem `GL_GPU_DISJOINT_EXT` (GL 1798, 1812).
21. GL: stride 0 / stride > limite passam a validação de vertex input (GL 3229).
22. GL ES: `bindTextureMip` dentro de render pass torna o FBO incompleto (GL 2016).
23. GL: limites de textura 3D/array/cube não verificados; sem `glGetError` após alocar (GL 985).
24. GL: destruir uma textura a meio do pass apaga o FBO corrente (GL 1686).
25. GL: contas de tamanho em 32 bits (drawIndexed em wasm32, readback) (GL 2065, 2385).

### Fugas / trabalho perdido
26. VK: janela minimizada (ou antes do primeiro frame) recusa passes offscreen e compute, e o lixo acumula; o GL corre-os (VK 1937, 2443). Ref: Filament `VulkanCommands`.
27. VK: pools de descritores fixos; acabam com ~1100 draws com storage (VK 4503). Ref: Godot `_descriptor_set_pool_find_or_create`.
28. VK: destruir qualquer view/sampler deita fora todo o cache de sets de textura (VK 3303).
29. VK: `format_` global partilhado pelas janelas extra (VK 4714).

### Diferenças entre backends
30. VK limpa ligações de UBO/texturas em cada `beginRenderPass`/`beginComputePass`; GL mantém-nas (VK 2198).
31. Limites dos dispositivos (UBO dinâmicos, samplers por stage, `maxUniformBufferRange`, texturas por stage no ES/WebGL = 16) não verificados nem expostos em `Caps`.
32. VK sem fallback quando a memória DEVICE_LOCAL acaba.
33. NullDriver exige fragment shader, GL não (pipelines só de feedback).

### API em falta
- Device/context lost visível para a aplicação.
- `GLState` sem `resetState` público (ImGui ou outra lib que mexa no GL). Ref: Filament `OpenGLDriver::resetState`.
- `drawIndexed` sem `baseVertex`/`firstInstance`.
- Upload com row pitch e `updateTextureRegion` com profundidade/camadas.
- Map/unmap de buffers, clear de cor fora de passe, debug groups/markers.
- Android: Vulkan 1.1/1.2 com extensões (hoje exige 1.3) e pré-rotação. Ref: Filament `VulkanConstants.h`, Godot `swap_chain_resize`.

## Estado em 2026-12-17 (fim do dia)
- Feitos e publicados em `limpar-remendos` (até 97da99e): 1–31 e 33, exceto #12 e #32. O #22 era falso alarme (texturas imutáveis: o nível do anexo só tem de estar em [0, levels-1]); ficou um teste a cobri-lo.
- Desempenho medido com `tests/bench_driver` (Renoir, RADV/radeonsi): troca de pipeline VK 1050→870 ns; dispatch GL 3600→1100 ns (barreiras pendentes com bits por uso); troca de pipeline GL 640→380 ns (programas partilhados).
- Em aberto: #12 (16 versões por buffer), #32 (fallback de memória), 3 avisos de sync da camada 1.3.275 (provavelmente falsos positivos, não confirmados com camada nova), barreiras por dispatch no VK (precisa de seguir o estado dos recursos).
