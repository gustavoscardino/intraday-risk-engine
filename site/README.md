# Site do TCC sobre VaR intradiário

Site estático (sem etapa de build) que apresenta o TCC. Ele tem cinco abas:

- **Visão geral:** resultados, desenho do estudo, método e limitações.
- **Como funcionam:** gráficos interativos de cada modelo.
- **Replay interativo:** o motor C++ compilado para WebAssembly roda no navegador.
- **Comparação:** os resultados nativos das 30 ações, com Diebold–Mariano.
- **Arquitetura e qualidade:** diagramas, custo computacional e resultados dos testes com falhas.

A interface pública está em inglês.

## Rodar localmente

Os módulos ES e o WebAssembly não abrem por `file://`; é preciso um servidor HTTP. Na raiz do repositório:

```bash
python -m http.server 8080 -d site
```

Depois, abra <http://localhost:8080>.

## Publicar no GitHub Pages (backup)

O workflow [`.github/workflows/pages.yml`](../.github/workflows/pages.yml) publica a pasta `site/` (sem `tools/`) a cada push na `main` que mexa nela. Ele também pode ser disparado à mão, em *Actions → Publish site → Run workflow*.

Configuração única, no GitHub: *Settings → Pages → Build and deployment → Source: **GitHub Actions***. O site fica em `https://<usuário>.github.io/intraday-risk-engine/`.

## Publicar no Vercel (site principal)

1. Importe o repositório no Vercel (*Add New → Project*).
2. Em **Root Directory**, escolha `site`.
3. Em **Framework Preset**, use `Other`. Deixe **Build Command** e **Install Command** vazios e **Output Directory** como `.` (o padrão).
4. Clique em *Deploy*.

O `vercel.json` define o tipo `application/wasm` e o cache dos arquivos do motor. O `.vercelignore` tira a pasta `tools/` do site publicado. Cada push na branch configurada gera um novo deploy.

## Estrutura

```text
site/
├── index.html              página única com as cinco abas
├── css/style.css
├── js/
│   ├── app.js              roteador por hash (#overview, #how, ...), carrega cada aba sob demanda
│   ├── i18n.js, strings.js textos em inglês; t('chave', {variáveis})
│   ├── data.js             lê data/*.json
│   ├── engine.js           cliente do worker: runComparison(), tailFactors()
│   ├── engine.worker.js    carrega engine/rcaviar.js (WebAssembly) num Web Worker
│   ├── sources.js          ReplaySource e Player (a LiveSource do nível C segue a mesma interface)
│   ├── charts.js           cores dos modelos e utilitários do ECharts
│   └── tabs/               uma aba por arquivo
├── engine/                 motor compilado: rcaviar.js, .wasm e .data (os CSVs de preços embutidos)
├── data/                   resultados exportados do replay de uma ação
├── assets/                 diagramas de arquitetura (SVG), favicon e PDFs da monografia e da apresentação
├── vendor/                 ECharts 5.5.0 (licença Apache-2.0, ECHARTS_LICENSE.txt)
├── tools/                  scripts que geram engine/ e data/ (não são publicados)
└── vercel.json
```

## Atualizar os resultados

Os arquivos em `data/` são gerados a partir das saídas do replay nativo. Depois de mudar código ou dados:

```bat
evaluation\run_comparison.bat --out evaluation\comparison  :: atualiza as tabelas publicadas das 30 ações
python site\tools\export_data.py   :: gera site/data/*.json e copia os diagramas
```

## Atualizar os PDFs para download

Depois de gerar `docs/thesis/main.pdf`, copie o arquivo para `site/assets/thesis.pdf`.

Para atualizar o PDF da apresentação, rode `python docs/presentation/tools/export_presentation.py` na raiz do repositório, com o LibreOffice no PATH. O script exporta apenas os slides e atualiza o PDF em `docs/presentation/` e a cópia em `site/assets/presentation.pdf`.

Os botões na aba Overview usam as cópias de `site/assets/` nos dois serviços de hospedagem.

## Recompilar o motor WebAssembly

Recompile quando mudar o código C++ ou os CSVs de ativos e preços. Instale o CMake e o [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) (versão usada aqui, 4.0.10). As versões nativa e WebAssembly usam a mesma lista de fontes em [engine/CMakeLists.txt](../engine/CMakeLists.txt).

```powershell
# Windows (PowerShell). O padrão é o emsdk em %USERPROFILE%\emsdk
powershell -ExecutionPolicy Bypass -File site\tools\build_engine.ps1 -Emsdk C:\caminho\do\emsdk
```

```bash
# Linux/macOS, com o emsdk ativado (source emsdk_env.sh)
bash site/tools/build_engine.sh
```

A API exposta ao JavaScript fica em `engine/wasm/engine_api.cpp`:

- `tickers(dataset)`
- `run(dataset, ticker, windowDays, confidence, lambda, diurnal, exposure, benchmarkUpdates)`
- `tail(nu, confidence)`

Todas devolvem JSON. O resultado do WebAssembly foi conferido contra o motor nativo: as mesmas exceções e a mesma perda pinball.
