from pathlib import Path
import re
import sys

import subprocess


def module_hints(entries):
    records = output.with_suffix('.api')
    hints = output.with_suffix('.inc')
    records.write_bytes(''.join('AlphaAPI1:' + '\n'.join('\t'.join(row) for row in [header, *rows]) + '\0'
                                for header, rows in entries).encode())
    subprocess.run([sys.argv[5], 'hints', '-', 'compat', records, '-', hints], check=True)
    return hints.read_text(encoding='utf-8')


def generate(api, header, hints):
    header = re.sub(r'^#if ALPHA_DOCUMENT_FORMATS\n.*?^#endif\b', '', header, flags=re.M | re.S)
    accessors = re.findall(r'^inline Alpha::Engine::(\w+) (\w+)\(const Alpha::Engine::NativeContext&', api, re.M)
    bodies = {n: body for n, body in re.findall(r'^(?:class|struct) (\w+) \{(.*?)^\};', header, re.M | re.S)}
    types = {'float': 'number', 'double': 'number', 'bool': 'boolean',
             'detail::SharedKey': 'string', 'detail::SharedValue': 'string', 'detail::SharedCounter': 'integer',
             'std::string_view': 'string', 'std::string': 'string', 'Status': '?boolean'}
    reachable = []

    def typename(cpp):
        if cpp.startswith('Result<'):
            return '?' + typename(cpp[7:-1])
        if cpp in bodies:
            if cpp not in reachable:
                reachable.append(cpp)
            return '@Alpha::Engine::' + cpp
        if cpp in types:
            return types[cpp]
        if cpp in ('std::uint32_t', 'std::uint64_t', 'std::int64_t', 'std::size_t', 'int', 'WindowId'):
            return 'integer'
        raise ValueError('unsupported compatibility type: ' + cpp)

    entries, services = [], []
    for name, root in accessors:
        if name not in bodies:
            continue
        entries.append((['function', root, typename(name)], []))
        services.append(f'''{{"{root}", NativeOp::Function, 0, native::scoreArguments<>,
        [](void* context, const NativeValue*) noexcept {{
            return native::resultValue(::{root}(*static_cast<const NativeContext*>(context)));
        }}}}''')
    if not services:
        raise ValueError('no service accessors match the SDK header')
    definitions = []
    for owner in reachable:
        rows, functions = [], []
        body = bodies[owner].split('public:')[-1].split('private:')[0]
        for result, method, params in re.findall(
                r'^    (?:\[\[nodiscard\]\] )?([\w:<>]+) (\w+)\(([^()]*)\) const\b', body, re.M):
            args = [arg.strip().rsplit(' ', 1) for arg in params.split(',') if arg.strip()]
            kind = typename(result)
            rows.append(['method', method, kind, *(f'{key}:{typename(t)}' for t, key in args)])
            op = 'CheckedMethod' if kind.startswith('?') else 'Method'
            types_list = ', '.join(t for t, _ in args)
            values = ', '.join(f'argument<{t}>(args[{i}])' for i, (t, _) in enumerate(args))
            functions.append(f'''{{"{method}", NativeOp::{op}, {len(args)}, scoreArguments<{types_list}>,
            [](void* data, const NativeValue* args) noexcept {{
                return resultValue(static_cast<{owner}*>(data)->{method}({values}));
            }}}}''')
        for t, fields in re.findall(r'^    (float|double|int|bool) ([^;()]+);', body, re.M):
            for key in re.sub(r'\{[^}]*\}', '', fields).split(','):
                key = key.strip()
                rows.append(['field', key, typename(t)])
                functions.append(f'''{{"{key}", NativeOp::Get, 0, scoreArguments<>,
            [](void* data, const NativeValue*) noexcept {{
                return value(static_cast<{owner}*>(data)->{key});
            }}}},
        {{"{key}", NativeOp::Set, 1, scoreArguments<{t}>,
            [](void* data, const NativeValue* args) noexcept {{
                static_cast<{owner}*>(data)->{key} = argument<{t}>(*args);
                return NativeValue{{}};
            }}}}''')
        if not functions:
            raise ValueError('no public members found on ' + owner)
        entries.append((['value-type', 'Alpha::Engine::' + owner], rows))
        definitions.append(f'''
template<> const NativeType& returnedType<{owner}>() noexcept {{
    static const NativeFunction functions[]{{
        {", ".join(functions)}
    }};
    static const NativeType type{{"Alpha::Engine::{owner}", functions, std::size(functions)}};
    return type;
}}''')

    metadata = module_hints(entries) if hints else 'nullptr'
    declarations = ''.join(f'template<> const NativeType& returnedType<{t}>() noexcept;\n' for t in reachable)
    return f'''#include "api/Engine.hpp"
#include <Alpha/Engine/detail/NativeValue.hpp>
namespace Alpha::Engine::detail {{
namespace native {{
{declarations}
{"".join(definitions)}
}}
const NativeApi* coreApi() noexcept {{
    static const NativeFunction functions[]{{{", ".join(services)}}};
    static const NativeApi api{{{{.functions = functions, .functionCount = std::size(functions)}}, {metadata}}};
    return &api;
}}
}}
'''


if __name__ == '__main__':
    api, header, output = (Path(arg) for arg in sys.argv[1:4])
    declarations = '\n'.join(p.read_text() for p in [header, *map(Path, sys.argv[6:])])
    output.write_text(generate(api.read_text(), declarations, sys.argv[4] == '1'), encoding='utf-8')
