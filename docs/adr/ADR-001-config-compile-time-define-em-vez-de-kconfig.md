# ADR-001: Config compile-time (#define) em vez de Kconfig

- **Status**: accepted
- **Date**: 2026-07-17
- **Deciders**: Rafael Costa (autor do plano Módulo Cérebro)
- **Tags**: config, build, cerebro, kconfig

## Context

A spec de design do Módulo Cérebro (§8 "Configuração (Kconfig)") esboça um menu Kconfig
para os parâmetros configuráveis da fatia:

```
menu "Módulo Cérebro"
  choice  FONTE ATIVA   default CTRL_SRC_BENCH   # única selecionável nesta fatia
          # CTRL_SRC_ESPNOW_RX / CTRL_SRC_CRSF_UART: listadas como futuras
  int     CONTROL_TIMEOUT_MS   default 300        # placeholder de bancada
  int     CONTROL_PERIOD_MS    default 20
  choice  CORPO ATIVO          default BODY_LOG
endmenu
```

Na fatia atual, porém, **cada `choice` tem uma única opção selecionável**: há uma só
fonte de controle real (`CTRL_SRC_BENCH` — bancada roteirizada) e um só corpo
(`BODY_LOG`). As demais fontes (`CTRL_SRC_ESPNOW_RX`, `CTRL_SRC_CRSF_UART`) e corpos
(`BODY_DIFF2`, `BODY_SERVO_PANTILT`) estão registradas como **futuras**, não implementadas.
Introduzir a infraestrutura Kconfig (arquivos `Kconfig.projbuild`, `sdkconfig`,
símbolos `CONFIG_*`) agora adicionaria superfície de build e um mecanismo de seleção
para escolhas que ainda não existem — configuração sem configurabilidade.

O código-base já expressa parâmetros de bancada por `#define` no `main/` — por exemplo
`RX_MAC_HARDCODED`, `WIFI_CHANNEL` e `PAIRING_PIN` em `app_main.c`. Um header de config
compile-time é o padrão vigente, coeso com o resto do módulo.

## Decision

**Os parâmetros da fatia são fixados em compile-time via `#define` num header dedicado
(`main/brain_config.h`), não via Kconfig.**

- `CONTROL_PERIOD_MS` (20) e `CONTROL_TIMEOUT_MS` (300) viram `#define` em
  `main/brain_config.h`, espelhando o surface previsto na spec §8.
- A seleção de fonte ativa (`CTRL_SRC_BENCH`) e de corpo ativo (`BODY_LOG`) permanece
  em compile-time: a fonte é iniciada explicitamente em `app_main` e o corpo é resolvido
  por `body_active()` (seleção compile-time de um único corpo).
- **NÃO** se introduz Kconfig, `Kconfig.projbuild`, símbolos `CONFIG_*` nem seleção por
  `menuconfig` nesta fatia.
- O menu Kconfig da spec §8, o strap de hardware e a config por NVS ficam como
  **encaixe reservado** — a serem adotados quando existir >1 opção real por eixo de
  configuração (segunda fonte de controle ou segundo corpo).

## Consequences

### Positive
- Casa com o padrão `#define` já usado no `main/` (`RX_MAC_HARDCODED`, `WIFI_CHANNEL`,
  `PAIRING_PIN`) — coerência e menor carga cognitiva.
- Zero infraestrutura de build extra: sem `sdkconfig` a versionar/dessincronizar, sem
  símbolos `CONFIG_*` a manter para escolhas de opção única.
- YAGNI: não se constrói mecanismo de seleção para fontes/corpos que ainda não existem.
- Mudar um valor de bancada é editar um header e recompilar — direto e rastreável em Git.

### Negative
- Reconfigurar exige recompilar (sem ajuste em runtime via `menuconfig`/NVS). Aceitável:
  são parâmetros de bancada, não de operação em campo.
- Quando surgir a 2ª fonte ou o 2º corpo, será preciso migrar de `#define` para Kconfig
  (ou strap/NVS) — custo adiado, não eliminado. O surface do header foi mantido
  espelhando a spec §8 justamente para tornar essa migração mecânica.

### Neutral
- `main/brain_config.h` documenta explicitamente que espelha o surface do Kconfig
  previsto e que Kconfig/strap/NVS são encaixe reservado — o leitor futuro encontra a
  trilha para evoluir.

## Links
- Spec: `docs/superpowers/specs/2026-07-14-modulo-cerebro-design.md` §8 (Configuração), §12 (fatias seguintes)
- Plano: `docs/superpowers/plans/2026-07-14-modulo-cerebro.md` Task 5
- Implementação: `main/brain_config.h`
