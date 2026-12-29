# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.0] - 2026-12-29

### Added
- **Permission Groups & Node Resolver**: `power`-ordered group inheritance supporting `bool`, `int`, and `string` nodes with wildcard matching and SQLite-backed assignments via `SKS-Core`.
- **Condition Engine & IoC (`ConditionType::Custom`)**: Built-in conditions (`always_active`, `op`, `playtime`, `dimension`, `and`/`or`/`not`) plus lock-free custom condition evaluator registration for decoupled plugins.
- **Public Contract (`sks-ranks-api`)**: Header-only `IRankService` and `RankChangedEvent` contracts with zero reverse dependencies.
- **PAPI-Driven Chat Formatting**: Single-pass chat formatting powered by `SKS-Core::placeholder()` with exported `sks_rank_primary`, `sks_rank_prefix`, `sks_rank_suffix`, and `sks_rank_node` placeholders.
- **Forms, Commands & Localization**: Added rank management forms and unified `/rank` commands (`list`, `info`, `create`, `del`, `give`, `take`, `node set/del/list`, `condition`, `reload`, `export`) with `zh_CN` and `en_US` language files.

### Changed
- Initialize `SKS-Ranks` repository from `Shulker-Studio/levilamina-mod-template` (AGPL-3.0).
