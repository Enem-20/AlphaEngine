import os
import re
import sys
from functools import lru_cache
from pathlib import Path


SKIP = re.compile(r'''
    ^[ \t]*\#[ \t]*(?:line[ \t]+)?\d+[ \t]+"(?P<file>(?:\\.|[^"\\\n])*)"[^\n]*
  | ^[ \t]*\#[^\n]* | //[^\n]* | /\*[\s\S]*?\*/
  | R"(?P<delimiter>[^\\()\s]{0,16})\([\s\S]*?\)(?P=delimiter)"
  | "(?:\\.|[^"\\\n])*" | (?:u8|u|U|L|(?<!\w))'(?:\\.|[^'\\\n])*'
''', re.MULTILINE | re.VERBOSE)
TOKEN = re.compile(r'::|[\w$]+|\S')
CLASS = re.compile(r'(?:typedef )?(?:class|struct) ([\w$]+)(?: (?:final|sealed))?(?: : |$)')


@lru_cache(maxsize=None)
def canonical(path):
    return os.path.normcase(os.path.realpath(path))


def source_tokens(text, source):
    target = canonical(source)
    active = False
    start = 0
    for match in SKIP.finditer(text):
        if active:
            yield from TOKEN.findall(text, start, match.start())
        if match['file'] is not None:
            path = re.sub(r'\\(["\\])', r'\1', match['file'])
            active = not path.startswith('<') and canonical(path) == target
        start = match.end()
    if active:
        yield from TOKEN.findall(text, start)


def candidates(tokens):
    scope = ()
    parents = []
    declaration = []
    groups = []
    for token in tokens:
        if token in ('(', '['):
            if (not groups and token == '(' and declaration
                    and declaration[-1] in ('alignas', '__declspec', '__attribute__', '__pragma')):
                declaration.pop()
            groups.append(')' if token == '(' else ']')
        elif groups:
            if token == groups[-1]:
                groups.pop()
        elif token == '{':
            constraint = declaration[:1] == ['template'] and declaration[-1:] == ['requires']
            parents.append((scope, constraint))
            nested = None
            if scope is not None:
                if declaration[:1] == ['inline']:
                    declaration.pop(0)
                if declaration[:1] == ['namespace']:
                    nested = scope + tuple(t for t in declaration[1:] if t not in ('::', 'inline'))
                elif declaration == ['extern']:
                    nested = scope
                elif match := CLASS.match(' '.join(declaration)):
                    name = match[1]
                    yield '::' + '::'.join(scope + (name,)), name
            scope = nested
            declaration.clear()
        elif token == '}' and parents:
            scope, constraint = parents.pop()
            declaration = ['template'] if constraint else []
        elif token == ';':
            declaration.clear()
        elif scope is not None:
            declaration.append(token)


def main(preprocessed, source, output):
    text = Path(preprocessed).read_text(encoding='utf-8-sig', errors='replace')
    names = candidates(source_tokens(text, source))
    Path(output).write_text(''.join(f'append<{qualified}>(entries, "{name}");\n'
                                    for qualified, name in names), encoding='utf-8')


if __name__ == '__main__':
    main(*sys.argv[1:])
