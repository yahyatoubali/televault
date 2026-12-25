## Description

Brief description of what this PR does and why.

## Type of Change

- [ ] Bug fix (non-breaking change that fixes an issue)
- [ ] New feature (non-breaking change that adds functionality)
- [ ] Breaking change (fix or feature that changes existing behavior)
- [ ] Documentation update

## Checklist

- [ ] Branch is based on `main` (the trunk)
- [ ] Build passes: `cmake -B build -DCMAKE_BUILD_TYPE=Debug -DTV_BUILD_TESTS=ON && cmake --build build -j$(nproc)`
- [ ] All tests pass: `ctest --test-dir build --output-on-failure`
- [ ] New code includes tests (if applicable)
- [ ] Bug fixes include a test that verifies the fix (if applicable)

## Related Issues

Closes #<!-- issue number -->
