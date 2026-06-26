## Summary

Describe the user-visible and implementation changes.

## Validation

- [ ] Added or updated a focused regression for observable behavior
- [ ] Ran the relevant focused checks
- [ ] Ran `./ci/run` or explained why a full run is not available
- [ ] Updated documentation/examples for public behavior changes
- [ ] Did not add generated output, local archives, or vendor changes unrelated to this PR

## Boundary review

- [ ] Public `core`/`std` APIs do not expose backend or target ABI implementation details
- [ ] Direct compiler behavior remains in `gvc`; package-build behavior remains external to this repository
