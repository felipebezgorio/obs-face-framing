# Guia de configurações

[English](SETTINGS.md) | **Português (Brasil)**

Para que serve cada opção do filtro **Enquadramento Automático (Face Tracking)** e quando mexer nela.

Para abrir: clique com o botão direito na fonte ou cena da webcam > **Filtros** > **Enquadramento Automático (Face Tracking)**. As mudanças valem na hora, sem reiniciar o OBS. Deixe o mouse parado sobre uma opção para ver um resumo dela.

No topo, **Estado** mostra se o filtro está acompanhando um rosto, procurando um rosto, sem ser exibido ou com falha. O texto não muda sozinho: clique em **Atualizar estado**.

## Resumo

| Opção | Faixa | Padrão | Mexa quando |
|---|---|---|---|
| Tamanho do rosto | 15 a 60 % | 35 % | o rosto aparece pequeno ou grande demais |
| Zoom máximo | 1 a 4x | 2x | a imagem fica borrada, ou falta zoom |
| Posição vertical do rosto | 25 a 60 % | 42 % | sobra ou falta espaço acima da cabeça |
| Suavidade | 0 a 100 % | 50 % | a câmera se move rápido ou devagar demais |
| Sensibilidade a movimentos | 0 a 100 % | 50 % | a câmera se mexe à toa, ou demora a reagir |
| Quando o rosto sumir | 2 opções | Voltar ao quadro inteiro | você sai da frente da câmera com frequência |
| Esperar antes de abrir o quadro | 2 a 30 s | 5 s | o quadro abre cedo ou tarde demais |
| Centralizar na área visível da cena | liga/desliga | Ligado | quase nunca |
| Não enquadrar quando esta cena for aberta sozinha | liga/desliga | Ligado | você quer o enquadramento também na própria cena da webcam |

## Enquadramento

### Tamanho do rosto
Altura do rosto (da testa ao queixo) em relação à altura visível da facecam. O filtro ajusta o zoom para manter esse tamanho quando você se aproxima ou se afasta.

- **Aumente** (45 a 60 %) em facecam pequena, no canto da tela, para as expressões aparecerem.
- **Diminua** (20 a 30 %) para mostrar ombros, mãos ou o cenário.

O filtro só aproxima, nunca afasta além da imagem original. Se o rosto já aparece maior que o valor escolhido, diminuir não muda nada: afaste a câmera ou mostre uma parte maior da webcam na cena.

### Zoom máximo
Limite de aproximação. O zoom é digital: quanto maior, menos nítida a imagem.

- **1,5x** para webcam 720p.
- **2x** para 1080p.
- **Até 3x** para 4K, se a fonte também estiver em 4K no OBS. Dentro de uma cena 1080p, a imagem já chega reduzida: use os valores de 1080p.
- **1x** desliga o zoom. Aí a câmera só consegue acompanhar você se a webcam estiver recortada na cena.

**Aumente** se você senta longe e o rosto não chega ao tamanho escolhido. **Diminua** se a imagem ficar borrada ou granulada.

### Posição vertical do rosto
Onde fica o centro do rosto, contando a partir do topo da área visível.

- **Diminua** (30 a 38 %) para o rosto subir e aparecer mais do corpo.
- **Aumente** (45 a 55 %) para o rosto descer, se o cabelo, chapéu ou headset estiver sendo cortado.

## Movimento

### Suavidade
Velocidade da câmera **depois que ela começa a se mover**.

- **0 a 35 %**: rápida. Para quem se mexe muito ou reage de forma exagerada.
- **40 a 60 %**: equilibrada.
- **65 a 100 %**: lenta e calma. Para conversa, aula ou jogos tranquilos. Em movimentos bruscos, o rosto pode ficar um instante fora do centro.

### Sensibilidade a movimentos
Quanto você precisa se mover **para a câmera sair do lugar**.

| Valor | O rosto precisa se deslocar cerca de |
|---|---|
| 0 % | 28 % |
| 50 % | 14 % |
| 75 % | 10 % |
| 100 % | 7 % |

A referência é o lado menor da área visível, já com o zoom. Em uma facecam de 400 x 300 na tela, 14 % são uns 42 pixels da tela.

O zoom tem uma tolerância própria, que esta opção não muda: ele só se ajusta quando o tamanho do rosto varia cerca de 14 %, como ao se aproximar ou se afastar da câmera.

- **Diminua** se a câmera acompanha cada balançada de cabeça.
- **Aumente** se você fica fora do centro e ela não corrige.

### Qual das duas ajustar?

| O que você vê | O que fazer |
|---|---|
| A câmera se mexe a toda hora | Diminuir a **Sensibilidade** |
| Ela se mexe nas horas certas, mas é brusca | Aumentar a **Suavidade** |
| Ela demora a começar | Aumentar a **Sensibilidade** |
| Ela começa na hora, mas chega atrasada | Diminuir a **Suavidade** |

Mude uma de cada vez, em passos de 10 a 15 pontos.

## Quando você sai da frente da câmera

### Quando o rosto sumir
- **Voltar ao quadro inteiro**: depois da espera, abre suavemente até a imagem original. É a melhor escolha na maioria dos casos.
- **Manter o último enquadramento**: a câmera fica parada onde estava. Use se não quiser mostrar o resto do ambiente ou se o rosto some com frequência, como ao olhar para um segundo monitor.

### Esperar antes de abrir o quadro
Só aparece com *Voltar ao quadro inteiro*. Até esse tempo passar, a câmera fica parada.

- **2 a 4 s**: abre logo quando você levanta.
- **8 a 15 s**: evita que o quadro abra quando você vira o rosto, bebe água ou cobre o rosto com a mão.

## Área visível

### Centralizar na área visível da cena
Centraliza o rosto na parte da webcam que realmente aparece, e não no meio da imagem completa. Leva em conta o recorte feito na cena (Alt + arrastar), cenas dentro de cenas, grupos, caixas delimitadoras e o que fica fora da tela.

**Deixe ligado.** Desligue só se:

- a mesma webcam aparecer **ao mesmo tempo** com recortes diferentes, já que o filtro segue apenas o primeiro que encontrar, começando pela parte de baixo da lista de fontes;
- você quiser o rosto sempre no centro da imagem completa, por exemplo ao gravar a webcam sem recorte em separado.

O filtro considera a cena que está no ar. No Modo Estúdio, a prévia pode parecer descentralizada até você fazer a transição.

Ao trocar de cena, o enquadramento muda de uma vez. Se as duas mostrarem quase a mesma parte da webcam (diferença de até 3 %), a câmera nem se mexe. Se a webcam estiver nas duas cenas de uma transição, vale o recorte da cena que sai até o ponto de troca, e o da que entra depois dele. O filtro lê esse ponto no *Esmaecer para cor* e no *Stinger* com ponto de transição em tempo. Nas outras transições, e no *Stinger* com ponto em quadros ou com track matte, ele considera a metade.

Uma mudança de recorte na própria cena é feita com movimento suave, assim que a fonte parar de se mover ou de mudar de tamanho. Se a nova cena mostrar a webcam parcialmente fora da tela, a parte que fica de fora só é descontada quando a fonte está parada: a câmera se ajusta com um movimento suave logo depois da troca. Com a webcam fora do ar, o último enquadramento é mantido.

### Não enquadrar quando esta cena for aberta sozinha
Só aparece quando o filtro está em uma **cena**, como uma cena "Webcam" usada como fonte dentro da cena do jogo. No OBS, o filtro colocado nela vale para a própria cena, e não só para o lugar onde ela foi reutilizada.

- **Ligado**: o enquadramento vale só onde ela é usada dentro de outra cena. Aberta sozinha, ela mostra a imagem original.
- **Desligado**: ela também é enquadrada quando aberta sozinha.

O filtro considera a cena que está no ar. No Modo Estúdio, a prévia pode mostrar o enquadramento da cena que está no ar até você fazer a transição.

## Perfis prontos

Pontos de partida para ajustar ao seu gosto.

| Situação | Tamanho | Zoom máx. | Posição vertical | Suavidade | Sensib. | Rosto sumiu |
|---|---|---|---|---|---|---|
| Facecam pequena, jogo de ação | 50 % | 2x | 40 % | 40 % | 50 % | Quadro inteiro, 5 s |
| Jogo tranquilo, câmera calma | 40 % | 2x | 42 % | 70 % | 35 % | Quadro inteiro, 8 s |
| Conversa em tela cheia | 30 % | 1,5x | 40 % | 75 % | 35 % | Quadro inteiro, 10 s |
| Você se mexe ou levanta muito | 35 % | 2x | 42 % | 30 % | 70 % | Quadro inteiro, 3 s |
| Esconder o resto do quarto | 45 % | 2x | 42 % | 50 % | 50 % | Manter o último |

*Manter o último* não garante privacidade: o quadro começa aberto até o rosto ser encontrado. Para esconder algo de vez, use um filtro **Recorte e preenchimento** acima deste na lista.

## Problemas comuns

| Problema | O que tentar |
|---|---|
| A câmera não se move | Veja o **Estado** no topo da janela. Se ela estiver acompanhando um rosto, aumente o **Tamanho do rosto** e a **Sensibilidade**, e confira se o **Zoom máximo** está acima de 1x. |
| O rosto não chega ao centro | Você está perto da borda da imagem da webcam. Reposicione a câmera ou afaste-a. |
| O rosto não é detectado | Melhore a luz na frente do rosto e evite luz forte atrás. Perfil total e mão no rosto também atrapalham. |
| A câmera segue outra pessoa | O filtro escolhe o rosto maior e mais central e continua nele. Se ela **começou na pessoa errada**, peça para essa pessoa sair do quadro por mais de 2 segundos. Se **trocou enquanto você estava fora ou de rosto coberto**, volte ao mesmo lugar em até 1 minuto: a câmera retorna para você, desde que o seu rosto não apareça menor que o da outra pessoa. |
| A imagem está borrada | Diminua o **Zoom máximo** ou o **Tamanho do rosto**. |
| Voltar ao padrão | Botão **Redefinir** na janela de filtros. |
