# Face Framing para OBS Studio

[English](README.md) | **Português (Brasil)**

Um filtro nativo para o OBS Studio que encontra o seu rosto e o mantém bem enquadrado na facecam, movendo e aproximando a imagem com suavidade enquanto você se mexe. A ideia é parecida com a do Auto Frame do NVIDIA Broadcast, mas ele roda dentro do OBS e não exige placa da NVIDIA.

Feito para facecam de jogos e streaming: leve, calmo quando você está parado e atento ao recorte da câmera na cena.

## Recursos

- **Funciona como um filtro comum**, na webcam ou em uma cena que a contém. Sem câmera virtual e sem programa extra.
- **Enquadra o que o público realmente vê.** Leva em conta recortes, cenas dentro de cenas, grupos, caixas delimitadoras e o que fica fora da tela, para o rosto ficar no centro da parte visível.
- **Câmera calma.** Ignora pequenos movimentos de cabeça e acompanha os maiores com suavidade.
- **Pronto na troca de cena.** O rosto já aparece enquadrado na cena nova, em vez de deslizar até o lugar ao vivo.
- **Fica com você.** Um rosto menor ao fundo, ou um pôster, não tira a câmera de você.
- **Leve.** A detecção roda no processador, de 3 a 15 vezes por segundo, em uma única thread de prioridade baixa. Ela para quando a fonte está oculta.
- **Privado.** Tudo é processado no seu computador. O plugin não acessa a rede.
- **Interface em português e inglês.**

## Requisitos

| | |
|---|---|
| Sistema | Windows de 64 bits. Linux e macOS estão nos planos, mas ainda não estão disponíveis. |
| OBS Studio | Da versão 31.1 à 33. Testado com 31.1.2, 32.0.4 e 33.0.3. |
| Processador | Com AVX2: a maioria dos Intel desde 2013 e dos AMD desde 2015. |

O OBS 33 avisa que a organização de pastas usada aqui é antiga. Segundo a documentação do OBS, ela deixa de funcionar na versão 34, e então será preciso um pacote novo.

## Instalar

1. Baixe o zip mais recente em [Releases](https://github.com/felipebezgorio/obs-face-framing/releases).
2. Feche o OBS.
3. Extraia o zip na pasta do OBS, a que contém `bin`, `data` e `obs-plugins` (normalmente `C:\Program Files\obs-studio`). Se o Windows perguntar, aceite mesclar as pastas.
4. Abra o OBS, clique com o botão direito na webcam > **Filtros** > **+** em *Filtros de efeito* > **Enquadramento Automático (Face Tracking)**.

Para desinstalar, feche o OBS e apague `obs-plugins\64bit\obs-face-framing.dll` e a pasta `data\obs-plugins\obs-face-framing`.

## Configurações

Os valores padrão são um bom começo. O [guia de configurações](CONFIGURACOES.md) explica quando mexer em cada opção e traz perfis prontos.

| Opção | Padrão | O que faz |
|---|---|---|
| Tamanho do rosto | 35 % | Altura do rosto em relação à altura visível da câmera. Maior = mais zoom. |
| Zoom máximo | 2x | Limite do zoom digital. |
| Posição vertical do rosto | 42 % | Onde fica o centro do rosto, a partir do topo da área visível. |
| Suavidade | 50 % | Maior = câmera mais lenta e calma. |
| Sensibilidade a movimentos | 50 % | Maior = reage a movimentos menores. |
| Quando o rosto sumir | Voltar ao quadro inteiro | Ou manter o último enquadramento. |
| Esperar antes de abrir o quadro | 5 s | Tempo sem rosto até voltar ao quadro inteiro. |
| Centralizar na área visível da cena | Ligado | Centraliza o rosto na parte que o público realmente vê. |
| Não enquadrar quando esta cena for aberta sozinha | Ligado | Só aparece quando o filtro está em uma cena. Veja a dica abaixo. |

**Estado**, no topo da janela do filtro, mostra se ele está acompanhando um rosto, procurando um ou sem ser exibido.

> **Dica:** se você deixa a webcam em uma cena própria e a reutiliza em outras, coloque o filtro nessa cena. Ela é enquadrada onde for usada e mostra a imagem original quando aberta sozinha.

## Bom saber

- A câmera precisa de espaço para se mover. Sem zoom e sem recorte, ou com o rosto na borda da imagem da webcam, não há para onde deslocar o quadro.
- O zoom é digital: quanto maior, menos nítida a imagem.
- Se a mesma webcam aparecer duas vezes com recortes diferentes, o filtro segue só um deles.
- Quando uma transição mostra a webcam nas duas cenas, o enquadramento passa de uma para a outra no ponto de troca da transição.
- Outra pessoa ainda pode ficar com a câmera se o seu rosto sumir por um tempo e o dela for quase do tamanho do seu.
- Para esconder parte do ambiente de vez, use um filtro **Recorte e preenchimento** acima deste. O enquadramento não é um recurso de privacidade.

## Desempenho

Medido em um Intel i7-6700K com RTX 3060, com webcam simulada de 1080p a 30 fps, bibliotecas do OBS a 60 fps e nenhum jogo aberto:

- **Detector:** de 5 a 9 ms por análise, usando de 7 a 10 % de um núcleo do processador com o rosto sempre em movimento.
- **Renderização:** entre -0,1 e +0,2 ms por quadro, perto da variação normal entre medições.

## Como funciona

1. A placa de vídeo faz uma cópia pequena da imagem (320 px no lado maior, 512 px para rostos distantes), e a entrega dois ou três quadros depois, para a renderização nunca esperar.
2. O detector de rostos [YuNet](https://github.com/ShiqiYu/libfacedetection), embutido no plugin, roda em segundo plano.
3. Um operador de câmera virtual transforma detecções instáveis em movimento calmo: filtro 1€, zona morta com histerese e mola criticamente amortecida.
4. A placa de vídeo desenha o recorte final.

## Problemas e sugestões

Encontrou um problema ou tem uma ideia? Abra uma [issue](https://github.com/felipebezgorio/obs-face-framing/issues) com a versão do OBS, como a webcam está posicionada na cena e o log do OBS (menu **Ajuda**). As linhas do plugin começam com `[face-framing]`. Antes de publicar o log, veja se ele não tem informações pessoais, como nomes de pastas.

Para compilar, veja [BUILDING.md](BUILDING.md) (em inglês).

## Licença

GPL-2.0-or-later, como o OBS Studio. Veja [LICENSE](LICENSE) e, para as bibliotecas incluídas, [THIRD_PARTY.txt](THIRD_PARTY.txt).

Projeto independente, sem ligação com o OBS Studio ou a NVIDIA.
