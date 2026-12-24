//! The only things that the page can ask. It shows names of files that a virus may
//! have chosen: even if one of them managed to run code in the page, that code could
//! not start another program than these.

const ANTIVIRUS: &str = "/usr/bin/nexora-antivirus";
const SHIELD: &str = "/usr/bin/nexora-shield";

fn number(value: &str) -> bool {
    !value.is_empty() && value.len() < 10 && value.bytes().all(|c| c.is_ascii_digit())
}

/// The quarantine gives these names itself: letters, digits and dashes.
fn token(value: &str) -> bool {
    !value.is_empty() && value.len() < 100 && !value.starts_with('-') && value.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-' || c == b'_')
}

pub fn file(value: &str) -> bool {
    value.starts_with("file:///") && value.len() < 16384 && !value.contains(['\0', '\n', '\t'])
}

/// The command for an order of the page, or nothing when it is not an allowed one.
pub fn command(order: &str, values: &[String]) -> Option<Vec<String>> {
    let one = |good: fn(&str) -> bool| (values.len() == 1 && good(&values[0])).then(|| values[0].as_str());
    let none = values.is_empty();
    let words: Vec<&str> = match order {
        "status" if none => vec![ANTIVIRUS, "status", "--machine"],
        "quarantine" if none => vec![ANTIVIRUS, "quarantine", "--machine"],
        "history" if none => vec![ANTIVIRUS, "history", "--machine"],
        "guard-on" if none => vec![ANTIVIRUS, "guard", "on"],
        "guard-off" if none => vec![ANTIVIRUS, "guard", "off"],
        "keep" if values.len() == 2 && file(&values[0]) && values[1].len() < 300 => vec![ANTIVIRUS, "keep", "--name", &values[1], &values[0]],
        "restore" => vec![ANTIVIRUS, "restore", one(token)?],
        "erase" => vec![ANTIVIRUS, "erase", one(token)?],
        "ignore" => vec![ANTIVIRUS, "ignore", one(file)?],
        "shield" if none => vec![SHIELD, "status", "--machine"],
        "findings" if none => vec![SHIELD, "list", "--machine"],
        "stop" => vec![SHIELD, "stop", one(number)?],
        // These change the system: the password of the person is asked.
        "install" if none => vec!["pkexec", ANTIVIRUS, "install"],
        "update" if none => vec!["pkexec", ANTIVIRUS, "update"],
        "daily-on" if none => vec!["pkexec", ANTIVIRUS, "daily", "on"],
        "daily-off" if none => vec!["pkexec", ANTIVIRUS, "daily", "off"],
        "shield-on" if none => vec!["pkexec", SHIELD, "on"],
        "shield-off" if none => vec!["pkexec", SHIELD, "off"],
        "allow" => vec!["pkexec", SHIELD, "allow", one(number)?],
        _ => return None,
    };
    Some(words.into_iter().map(String::from).collect())
}

/// The command for a scan: "quick", "full", or files.
pub fn scan(kind: &str, files: &[String]) -> Option<Vec<String>> {
    let mut words: Vec<String> = [ANTIVIRUS, "scan", "--machine"].map(String::from).into();
    match kind {
        "quick" | "full" if files.is_empty() => words.push(kind.into()),
        "files" if !files.is_empty() && files.iter().all(|item| file(item)) => {
            words.push("--".into());
            words.extend_from_slice(files);
        }
        _ => return None,
    }
    Some(words)
}

/// An address that keeps every byte of the name, whatever its encoding.
pub fn uri(path: &[u8]) -> String {
    let mut text = String::from("file://");
    for &c in path {
        if c.is_ascii_alphanumeric() || b"/-_.~".contains(&c) {
            text.push(c as char);
        } else {
            text.push_str(&format!("%{c:02X}"));
        }
    }
    text
}

#[cfg(test)]
mod tests {
    use super::*;

    fn list(values: &[&str]) -> Vec<String> {
        values.iter().map(|item| item.to_string()).collect()
    }

    #[test]
    fn ordinary_orders() {
        assert_eq!(command("status", &[]).unwrap(), [ANTIVIRUS, "status", "--machine"]);
        assert_eq!(command("allow", &list(&["12"])).unwrap(), ["pkexec", SHIELD, "allow", "12"]);
        assert_eq!(command("keep", &list(&["file:///a%20b", "Win.Test-1"])).unwrap(), [ANTIVIRUS, "keep", "--name", "Win.Test-1", "file:///a%20b"]);
        assert_eq!(scan("quick", &[]).unwrap().last().unwrap(), "quick");
        assert_eq!(scan("files", &list(&["file:///a", "file:///b"])).unwrap()[3..], ["--", "file:///a", "file:///b"]);
    }

    #[test]
    fn everything_else_is_refused() {
        for (order, values) in [
            ("", vec![]),
            ("daemon", vec![]),
            ("status", vec!["x"]),
            ("stop", vec![]),
            ("stop", vec!["-1"]),
            ("stop", vec!["1 2"]),
            ("stop", vec!["1", "2"]),
            ("allow", vec!["1;id"]),
            ("allow", vec!["99999999999"]),
            ("restore", vec!["../../etc/passwd"]),
            ("erase", vec!["--all"]),
            ("ignore", vec!["/etc/passwd"]),
            ("ignore", vec!["file:///a\nb"]),
            ("keep", vec!["--name"]),
            ("keep", vec!["-x", "y"]),
            ("install", vec!["firefox"]),
        ] {
            assert!(command(order, &list(&values)).is_none(), "{order} {values:?}");
        }
        assert!(scan("files", &[]).is_none());
        assert!(scan("files", &list(&["--guard"])).is_none());
        assert!(scan("quick", &list(&["file:///a"])).is_none());
        assert!(scan("everything", &[]).is_none());
    }

    #[test]
    fn any_name_becomes_an_address() {
        assert_eq!(uri(b"/home/a/caf\xe9 %20#?.txt"), "file:///home/a/caf%E9%20%2520%23%3F.txt");
        assert!(file(&uri(b"/x\ny\t\0")));
    }
}
