# Amtech EQ

Equalizador paramétrico em JUCE (C++), formato VST3 (e Standalone para testes), para o Ableton Live no Windows.

## Como compilar (Windows)

1. Instale o Visual Studio 2022 (carga "Desenvolvimento para desktop com C++"), o CMake e o Git.
2. Na pasta do projeto:

       cmake -B build
       cmake --build build --config Release

   Na primeira vez o CMake baixa o JUCE sozinho, então demora um pouco.
3. O arquivo `Amtech EQ.vst3` fica em `build\AmtechEQ_artefacts\Release\VST3\`.
   Copie a pasta/arquivo para `C:\Program Files\Common Files\VST3` (precisa de administrador).
4. No Ableton: Preferências > Plug-ins > ativar as pastas de VST3 e clicar em Rescan.

Também sai um `Amtech EQ.exe` (Standalone) em `build\AmtechEQ_artefacts\Release\Standalone\`, bom para testar sem abrir o Ableton.

## Arquivos

- `Source/EQDsp.h`: tipos de banda, projeto dos filtros e biquad.
- `Source/Analyzer.h`: analisador de espectro (fila de áudio + FFT na thread da interface).
- `Source/PluginProcessor.*`: motor de áudio (24 bandas, dinâmica, sidechain, 3 modos de fase, EQ Match, A/B, histórico, MIDI learn).
- `Source/PluginEditor.*`: interface (curva, espectro, painel da banda, piano, controles).

## O que tem

- 24 bandas; tipos: sino, shelf grave/agudo, corte grave/agudo, notch, passa-banda, tilt.
- Cortes de 6 a 96 dB/oitava e brickwall (Butterworth de ordem 32).
- Canal por banda: estéreo, esquerdo, direito, Mid, Side (em todos os modos de fase).
- EQ dinâmico por banda: limiar, alcance, ataque, release e detector com sidechain externo.
- Fase: latência zero, natural (processamento a 2x) e linear (3 qualidades).
- Analisador antes/depois, velocidade, escala em dB e inclinação; spectrum grab (botão ou Alt+clique).
- Detecção de colisão com outras instâncias do plugin no mesmo projeto (faixas vermelhas no gráfico).
- EQ Match (captura fonte e referência, cria até 8 bandas de sino).
- Solo de banda, ganho automático, ganho de saída, A/B, desfazer/refazer, teclado de piano, MIDI learn.

## Como usar o gráfico

Duplo clique no vazio cria banda · arrastar o ponto muda frequência e ganho · roda do mouse muda o Q · duplo clique no ponto desliga a banda · botão direito no ponto abre o menu (remover, solo, dinâmica) · Delete remove a banda selecionada.

## Limitações conhecidas

- Fase natural é uma aproximação (filtros a 2x de sample rate), não a mesma coisa da fase natural da FabFilter.
- Em fase linear, a dinâmica funciona, mas a resposta é recalculada cerca de 15 vezes por segundo, então é mais lenta que nos outros modos.
- Surround não está implementado (só mono e estéreo; o Ableton também só usa isso em efeitos).
- No Ableton, efeitos de áudio normalmente não recebem MIDI, então o MIDI learn interno só funciona em hosts que enviam MIDI ao plugin. No Ableton, use o mapeamento MIDI do próprio Live (Cmd/Ctrl+M) nos parâmetros expostos.
- Testado só em simulação (Linux, sem placa de som): faltam testes no Ableton real e no Windows.
