# Contributing

Contributions are welcome: measurements, fixes, firmware, host tools, skills.

## Original work only

Everything in this repository must be original work, written by you or by your AI assistant, and released under the
licences in [README.md](README.md#licences). Nothing copyrighted by someone else is added, even in part.

Not allowed in the repository:

- Datasheets, application notes, reference designs, standards documents or manuals, in any form: files, screenshots,
  copied text, copied tables, redrawn schematics.
- Code or configuration files from chip makers, from debug probe products or from other projects, including files converted
  to another format.

Allowed:

- Facts: register addresses, pin numbers, ranges, timings, request formats. Facts are not protected by copyright, but
  the way a document presents them is. Learn the fact, then write it down in your own words and in this repository's
  own structure. Say how you learned it: measured on your own board, or read from a named source.
- References: name the source and link to it. Do not copy it.
- Part numbers and makers' names, to say which part is meant.

Open-source dependencies are used under their own licences and are not copied into the repository. Every source file
starts with an SPDX licence identifier.

## Say what was tested

A claim is either tested, and says on what hardware and with what instrument, or it is marked as not tested. A
measurement names the meter it was compared with.

## Pull request checklist

- [ ] Only original work; sources listed as references.
- [ ] Tested on hardware (say which revision and with what instruments), or marked as an AI draft.
- [ ] Nothing that drives a target or feeds it is on by default.
