//! What a shader takes in and gives out: vertex inputs, constant buffers with the place of each matrix, textures. Read from
//! the interface that every shader has to declare. The code itself is neither kept nor written anywhere.
use std::collections::HashMap;
use std::fmt::Write;

/// One line per thing. Empty when the format isn't known.
pub fn describe(code: &[u8]) -> String {
    if code.starts_with(&0x0723_0203u32.to_le_bytes()) {
        spirv(code)
    } else if code.starts_with(b"DXBC") {
        dxil(code).unwrap_or_default()
    } else {
        String::new()
    }
}

#[derive(Clone, Copy)]
enum Type {
    Number(char, u32),
    Vector(u32, u32),
    Matrix(u32, u32),
    /// Element, length (0: as long as the buffer).
    Array(u32, u32),
    Struct,
    Pointer(u32),
    /// 1D, 2D, 3D, cube, -, buffer, subpass; how it is used: 1 sampled, 2 written.
    Image(u32, bool, u32),
    Sampler,
    Structure,
}
#[derive(Default)]
struct Module {
    types: HashMap<u32, Type>,
    members: HashMap<u32, Vec<u32>>,
    constants: HashMap<u32, u32>,
    names: HashMap<u32, String>,
    member_names: HashMap<(u32, u32), String>,
    offsets: HashMap<(u32, u32), u32>,
    strides: HashMap<u32, u32>,
    decorations: HashMap<(u32, u32), u32>,
    variables: Vec<(u32, u32, u32)>,
}

impl Module {
    fn type_name(&self, t: u32) -> String {
        match self.types.get(&t) {
            Some(Type::Number(k, bits)) => format!("{k}{bits}"),
            Some(Type::Vector(of, n)) => format!("{}x{n}", self.type_name(*of)),
            Some(Type::Matrix(column, n)) => format!("matrix {n} of {}", self.type_name(*column)),
            Some(Type::Array(of, n)) => format!("{}[{}]", self.type_name(*of), if *n == 0 { "..".into() } else { n.to_string() }),
            Some(Type::Struct) => "struct".into(),
            Some(Type::Image(dim, array, used)) => format!(
                "{} {}{}", if *used == 2 { "writable" } else { "texture" }, ["1D", "2D", "3D", "cube", "rect", "buffer", "subpass"].get(*dim as usize).unwrap_or(&"?"), if *array { " array" } else { "" }),
            Some(Type::Sampler) => "sampler".into(),
            Some(Type::Structure) => "ray structure".into(),
            Some(Type::Pointer(to)) => self.type_name(*to),
            None => "?".into(),
        }
    }
    /// Matrices first of all: that is where positions come from. Four vectors in a row are often one too.
    fn layout(&self, s: u32, base: u32, depth: u32, out: &mut Vec<String>) {
        for (i, &m) in self.members.get(&s).into_iter().flatten().enumerate() {
            if out.len() >= 48 || depth > 3 {
                return;
            }
            let at = base + self.offsets.get(&(s, i as u32)).copied().unwrap_or(0);
            let name = self.member_names.get(&(s, i as u32)).filter(|n| !n.is_empty()).map_or(String::new(), |n| format!(" {n}"));
            let (inner, repeat) = match self.types.get(&m) {
                Some(Type::Array(of, n)) => (*of, format!("[{}] every {}", if *n == 0 { "..".into() } else { n.to_string() }, self.strides.get(&m).copied().unwrap_or(0))),
                _ => (m, String::new()),
            };
            if matches!(self.types.get(&inner), Some(Type::Struct)) {
                out.push(format!("+{at}{name} struct{repeat}:"));
                self.layout(inner, at, depth + 1, out);
            } else {
                out.push(format!("+{at}{name} {}{repeat}", self.type_name(inner)));
            }
        }
    }
}

fn spirv(code: &[u8]) -> String {
    let w: Vec<u32> = code.chunks_exact(4).map(|c| u32::from_le_bytes(c.try_into().unwrap())).collect();
    let mut m = Module::default();
    let text = |w: &[u32]| String::from_utf8_lossy(&w.iter().flat_map(|v| v.to_le_bytes()).take_while(|b| *b != 0).collect::<Vec<_>>()).into_owned();
    let mut i = 5;
    while i < w.len() {
        let (n, op) = ((w[i] >> 16) as usize, w[i] & 0xFFFF);
        if n == 0 || i + n > w.len() || op == 54 {
            break; // the functions aren't looked at
        }
        let a = &w[i + 1..i + n];
        i += n;
        match (op, a) {
            (5, [id, name @ ..]) => drop(m.names.insert(*id, text(name))),
            (6, [s, k, name @ ..]) => drop(m.member_names.insert((*s, *k), text(name))),
            (71, [id, 6, v]) => drop(m.strides.insert(*id, *v)),
            (71, [id, what, v]) => drop(m.decorations.insert((*id, *what), *v)),
            (72, [s, k, 35, v]) => drop(m.offsets.insert((*s, *k), *v)),
            (21, [id, bits, signed]) => drop(m.types.insert(*id, Type::Number(if *signed == 1 { 'i' } else { 'u' }, *bits))),
            (22, [id, bits, ..]) => drop(m.types.insert(*id, Type::Number('f', *bits))),
            (23, [id, of, k]) => drop(m.types.insert(*id, Type::Vector(*of, *k))),
            (24, [id, of, k]) => drop(m.types.insert(*id, Type::Matrix(*of, *k))),
            (25, [id, _, dim, _, array, _, used, ..]) => drop(m.types.insert(*id, Type::Image(*dim, *array == 1, *used))),
            (26, [id]) => drop(m.types.insert(*id, Type::Sampler)),
            (27, [id, image]) => drop(m.types.insert(*id, Type::Pointer(*image))),
            (28, [id, of, k]) => drop(m.types.insert(*id, Type::Array(*of, m.constants.get(k).copied().unwrap_or(0)))),
            (29, [id, of]) => drop(m.types.insert(*id, Type::Array(*of, 0))),
            (30, [id, of @ ..]) => {
                m.types.insert(*id, Type::Struct);
                m.members.insert(*id, of.to_vec());
            }
            (32, [id, _, to]) => drop(m.types.insert(*id, Type::Pointer(*to))),
            (43, [_, id, v, ..]) => drop(m.constants.insert(*id, *v)),
            (59, [kind, id, class, ..]) => m.variables.push((*id, *kind, *class)),
            (5341, [id]) => drop(m.types.insert(*id, Type::Structure)),
            _ => {}
        }
    }
    let mut lines = vec![];
    for &(id, kind, class) in &m.variables {
        let get = |what| m.decorations.get(&(id, what)).copied();
        let name = m.names.get(&id).filter(|n| !n.is_empty()).map_or(String::new(), |n| format!(" {n}"));
        let Some(Type::Pointer(to)) = m.types.get(&kind).copied() else { continue };
        let place = || format!("set {} binding {}", get(34).unwrap_or(0), get(33).unwrap_or(0));
        match (class, get(30)) {
            (1, Some(l)) => lines.push((0, l, format!("in {l}{name}: {}", m.type_name(to)))),
            (3, Some(l)) => lines.push((1, l, format!("out {l}{name}: {}", m.type_name(to)))),
            (2 | 9 | 12, _) => {
                let (of, many) = if let Some(Type::Array(of, n)) = m.types.get(&to) { (*of, format!(" x{n}")) } else { (to, String::new()) };
                let mut parts = vec![];
                m.layout(of, 0, 0, &mut parts);
                let what = if class == 9 { "push constants".into() } else { format!("{} {}{many}", place(), if class == 12 { "buffer" } else { "constants" }) };
                lines.push((2, get(34).unwrap_or(0) << 16 | get(33).unwrap_or(0), format!("{what}{name}: {}", parts.join(", "))));
            }
            (0, _) if get(33).is_some() => lines.push((3, get(34).unwrap_or(0) << 16 | get(33).unwrap_or(0), format!("{}{name}: {}", place(), m.type_name(to)))),
            _ => {}
        }
    }
    lines.sort();
    lines.into_iter().map(|l| l.2).collect::<Vec<_>>().join("\n")
}

/// Direct3D 12: the inputs and outputs by name. The rest isn't declared in a form this reads.
fn dxil(code: &[u8]) -> Option<String> {
    let u = |at: usize| code.get(at..at + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap()) as usize);
    let mut out = String::new();
    for i in 0..u(28)?.min(64) {
        let part = u(32 + i * 4)?;
        let title = match code.get(part..part + 4)? {
            b"ISG1" => "in",
            b"OSG1" => "out",
            _ => continue,
        };
        let data = part + 8;
        for k in 0..u(data)?.min(64) {
            let e = data + u(data + 4)? + k * 32;
            let name = data + u(e + 4)?;
            let name: String = code.get(name..)?.iter().take(64).take_while(|b| **b != 0).map(|b| *b as char).collect();
            let kind = ["?", "u32", "i32", "f32", "u16", "i16", "f16"].get(u(e + 16)?).unwrap_or(&"?");
            let _ = writeln!(out, "{title} {}: {name}{} {kind}x{}", u(e + 20)?, u(e + 8)?, code.get(e + 24)?.count_ones());
        }
    }
    Some(out.trim_end().into())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn broken_code_is_harmless() {
        for code in [&b""[..], b"DXBC", b"\x03\x02\x23\x07", &[0xFF; 64]] {
            assert_eq!(describe(code), "");
        }
        // Every way a file can be cut short, and lengths that point far outside.
        let mut dx = b"DXBC".to_vec();
        dx.extend([0u8; 24]);
        dx.extend([1u32, 36].iter().flat_map(|v| v.to_le_bytes()));
        dx.extend(b"ISG1");
        dx.extend([0u32, u32::MAX, u32::MAX].iter().flat_map(|v| v.to_le_bytes()));
        for n in 0..dx.len() {
            describe(&dx[..n]);
        }
        describe(&dx);
        let mut sp: Vec<u8> = [0x0723_0203u32, 0, 0, 9, 0, 5 << 16 | 28, 1, 2, 3].iter().flat_map(|v| v.to_le_bytes()).collect();
        describe(&sp);
        sp.truncate(30);
        describe(&sp);
    }
}
