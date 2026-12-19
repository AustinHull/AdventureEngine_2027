# Contributing

Thanks for helping build AdventureEngine_2027!

## Workflow

1. Open an issue first for anything larger than a bug fix, so the design can be discussed.
2. Fork, then branch from `main` (`feature/sprite-batcher`, `fix/swapchain-resize`).
3. Keep pull requests focused: one feature or fix each.
4. CI must pass on Linux and Windows. Warnings are errors in CI. Run `ctest --test-dir build/debug --output-on-failure` before pushing, and add tests for new code that doesn't need a GPU.
5. Debug builds must run **validation-clean**: no `[vulkan]` errors in the log.

## Code style

- C++20. Format with `clang-format` (config in `.clang-format`).
- Namespaces: `ae` for the engine, `ae::vk` for Vulkan helpers, `ae::editor` for the editor.
- Types `PascalCase`; functions and variables `camelCase`; members `m_name`; constants `kName`.
- Public headers live in `engine/include/adventure/...` and are included as `<adventure/...>`.
- Every Vulkan call that returns `VkResult` is checked (`AE_VK_CHECK`) or handled.
- Include VMA only through `adventure/render/Vma.h`.
- Prefer clear code with a short comment explaining *why* over clever code. Many readers are learning Vulkan from this codebase.

## Commit messages

Imperative mood, short summary line, then details if needed:

```
Add depth buffer to RenderTarget

Allocates a D32_SFLOAT image alongside the color target and
transitions it in MeshPass::record.
```

## License

By contributing, you agree that your contributions are licensed under the [MIT License](LICENSE).
