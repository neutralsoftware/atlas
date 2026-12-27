use std::io;
use std::path::{Path, PathBuf};

pub fn canonicalize(path: &Path) -> io::Result<PathBuf> {
    path.canonicalize().map(simplify)
}

#[cfg(not(windows))]
fn simplify(path: PathBuf) -> PathBuf {
    path
}

#[cfg(windows)]
fn simplify(path: PathBuf) -> PathBuf {
    use std::os::windows::ffi::OsStrExt;
    use std::path::{Component, Prefix};

    const MAX_PATH: usize = 260;

    let mut components = path.components();
    let mut simplified = match components.next() {
        Some(Component::Prefix(prefix)) => match prefix.kind() {
            Prefix::VerbatimDisk(drive) => PathBuf::from(format!("{}:\\", drive as char)),
            Prefix::VerbatimUNC(server, share) => {
                let mut root = std::ffi::OsString::from("\\\\");
                root.push(server);
                root.push("\\");
                root.push(share);
                root.push("\\");
                PathBuf::from(root)
            }
            _ => return path,
        },
        _ => return path,
    };
    simplified.extend(components.filter(|component| !matches!(component, Component::RootDir)));

    if simplified.as_os_str().encode_wide().count() >= MAX_PATH {
        return path;
    }
    simplified
}

#[cfg(all(test, windows))]
mod tests {
    use super::*;

    #[test]
    fn verbatim_paths_become_regular_paths() {
        for (input, expected) in [
            (r"\\?\D:\Games\Demo\project.atlas", r"D:\Games\Demo\project.atlas"),
            (r"\\?\UNC\server\share\project.atlas", r"\\server\share\project.atlas"),
            (r"D:\Games\project.atlas", r"D:\Games\project.atlas"),
        ] {
            assert_eq!(simplify(PathBuf::from(input)), PathBuf::from(expected));
            assert_eq!(simplify(PathBuf::from(input)).to_str(), Some(expected));
        }
    }

    #[test]
    fn long_paths_stay_verbatim() {
        let path = PathBuf::from(format!(r"\\?\D:\{}\project.atlas", "a".repeat(250)));
        assert_eq!(simplify(path.clone()), path);
    }
}
