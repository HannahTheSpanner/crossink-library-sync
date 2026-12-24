# Release notes

One file per release, named after its tag: `.github/release-notes/<tag>.md`,
for example `.github/release-notes/v2.0.0-library-sync.3.md`. Add it in the
same pull request as the changes it describes, so the notes are reviewed with
the code and are already in the commit that gets tagged.

When a tag is built, the `Publish release` job of
[`build-firmware.yml`](../workflows/build-firmware.yml) looks for the file
with that tag's name:

- **File present:** its text becomes the release notes, whether the tag was
  pushed with git or created from GitHub's "Draft a new release" form. Text
  typed into the form is replaced by the file.
- **First line `<!-- prerelease -->`:** the release is also marked as a
  pre-release. Use it while the CrossInk version underneath is a release
  candidate. The line is a comment, so it does not show in the published notes.
- **No file:** nothing changes from before. A tag pushed with git gets GitHub's
  generated notes, and a release published from the form keeps the text typed
  there.

Start the notes from [`../release-body.md`](../release-body.md), which says
which file is for which device and how to install it, then add what changed in
this version (the matching section of `CHANGELOG.md`).

So a release is one step once the pull request is merged: create the tag on
the merge commit, either with `git tag <tag> <commit>` and
`git push origin <tag>`, or from the release form with only the tag name
filled in. The workflow builds the images, attaches them and fills in the
notes.

Device-only releases (a tag such as `v2.0.0-library-sync.2-picco.1`) are built
from their own branch, whose copy of the workflow attaches just that device's
image.
