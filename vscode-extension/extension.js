const vscode = require('vscode')

const COLOR_SCOPES = [
{ id: 'keyword', scope: 'keyword', label: 'Keywords', default: '#C586C0' }
,{ id: 'import', scope: 'keyword.control.import', label: 'import', default: '#FFD700' }
,{ id: 'var', scope: 'keyword.control.var', label: 'var', default: '#90EE90' }
,{ id: 'fn', scope: 'keyword.control.function', label: 'fn', default: '#4EC9B0' }
,{ id: 'type', scope: 'storage.type', label: 'Types', default: '#DCDCAA' }
,{ id: 'function', scope: 'entity.name.function', label: 'Functions', default: '#569CD6' }
,{ id: 'builtin', scope: 'entity.name.function.builtin', label: 'Builtins', default: '#569CD6' }
,{ id: 'variable', scope: 'variable.parameter', label: 'Variables', default: '#FF8080' }
,{ id: 'number', scope: 'constant.numeric', label: 'Numbers', default: '#B5CEA8' }
,{ id: 'string', scope: 'string.quoted.double', label: 'Strings', default: '#CE9178' }
,{ id: 'interpolation', scope: 'string.interpolated', label: 'Interpolation', default: '#CE9178' }
,{ id: 'escape', scope: 'constant.character.escape', label: 'Escape', default: '#CE9178' }
,{ id: 'operator', scope: 'keyword.operator', label: 'Operators', default: '#D4D4D4' }
,{ id: 'separator', scope: 'punctuation.separator', label: 'Separator', default: '#D4D4D4' }
,{ id: 'bracket', scope: 'punctuation.bracket', label: 'Brackets', default: '#D4D4D4' }
,{ id: 'comment', scope: 'comment', label: 'Comments', default: '#D896FF' }
]

const KEYWORDS = [
{ name: 'let', detail: 'immutable var', doc: 'Declares an immutable variable.\n\n\`\`\`byt\nlet name = "Amash"\nlet age: int = 16\nlet flag = true\n\`\`\`' }
,{ name: 'var', detail: 'mutable var', doc: 'Declares a mutable variable.\n\n\`\`\`byt\nvar count = 0\nvar name: string = "hello"\n\`\`\`' }
,{ name: 'fn', detail: 'function', doc: 'Defines a function.\n\n\`\`\`byt\nfn add(a: int, b: int) -> int {\n    return a + b\n}\n\nfn greet(name: string) -> void {\n    print("Hello " + name)\n}\n\`\`\`' }
,{ name: 'if', detail: 'conditional', doc: 'Executes a block if condition is true.\n\n\`\`\`byt\nif (x > 5) {\n    print("big")\n}\n\`\`\`' }
,{ name: 'else', detail: 'else branch', doc: 'Alternative block.\n\n\`\`\`byt\nif (x > 5) {\n    print("big")\n} else {\n    print("small")\n}\n\`\`\`' }
,{ name: 'else if', detail: 'else if', doc: 'Chain multiple conditions.\n\n\`\`\`byt\nif (x > 10) {\n    print("large")\n} else if (x > 5) {\n    print("medium")\n} else {\n    print("small")\n}\n\`\`\`' }
,{ name: 'for', detail: 'range loop', doc: 'Loops over a numeric range.\n\n\`\`\`byt\nfor i in 0..10 {\n    print(i)\n}\n\`\`\`' }
,{ name: 'for in', detail: 'collection loop', doc: 'Loops over collection items.\n\n\`\`\`byt\nfor item in items {\n    print(item)\n}\n\`\`\`' }
,{ name: 'while', detail: 'while loop', doc: 'Loops while condition is true.\n\n\`\`\`byt\nwhile running {\n    update()\n}\n\`\`\`' }
,{ name: 'return', detail: 'return value', doc: 'Returns from a function.\n\n\`\`\`byt\nfn add(a, b) -> int {\n    return a + b\n}\n\`\`\`' }
,{ name: 'break', detail: 'exit loop', doc: 'Breaks out of a loop.\n\n\`\`\`byt\nfor i in 0..100 {\n    if (i == 10) { break }\n}\n\`\`\`' }
,{ name: 'continue', detail: 'skip iteration', doc: 'Skips to next iteration.\n\n\`\`\`byt\nfor i in 0..10 {\n    if (i % 2 == 0) { continue }\n    print(i)\n}\n\`\`\`' }
,{ name: 'import', detail: 'import module', doc: 'Imports a module.\n\n\`\`\`byt\nimport std\nimport math as m\nprint(m.sqrt(16))\n\`\`\`' }
,{ name: 'as', detail: 'type cast', doc: 'Casts a value to a type.\n\n\`\`\`byt\nlet x = value as int\nlet y = data as string\n\`\`\`' }
,{ name: 'native', detail: 'native function', doc: 'Declares a native function.\n\n\`\`\`byt\nnative print(text: string)\nnative len(arr: array) -> int\n\`\`\`' }
,{ name: 'struct', detail: 'struct', doc: 'Defines a structure.\n\n\`\`\`byt\nstruct Point {\n    x: int\n    y: int\n}\n\nlet p = Point(1, 2)\n\`\`\`' }
,{ name: 'class', detail: 'class', doc: 'Defines a class.\n\n\`\`\`byt\nclass Counter {\n    private count: int\n\n    fn inc() -> void {\n        self.count = self.count + 1\n    }\n}\n\`\`\`' }
,{ name: 'self', detail: 'self reference', doc: 'Refers to current instance.\n\n\`\`\`byt\nclass Counter {\n    fn set(v: int) -> void {\n        self.count = v\n    }\n}\n\`\`\`' }
,{ name: 'operator', detail: 'operator overload', doc: 'Overloads an operator.\n\n\`\`\`byt\noperator +(a: Point, b: Point) -> Point {\n    return Point(a.x + b.x, a.y + b.y)\n}\n\`\`\`' }
,{ name: 'private', detail: 'private member', doc: 'Marks member as private.\n\n\`\`\`byt\nclass BankAccount {\n    private balance: int\n}\n\`\`\`' }
,{ name: 'true', detail: 'boolean true', doc: 'Boolean literal true.\n\n\`\`\`byt\nvar isReady = true\n\`\`\`' }
,{ name: 'false', detail: 'boolean false', doc: 'Boolean literal false.\n\n\`\`\`byt\nvar isDone = false\n\`\`\`' }
,{ name: 'and', detail: 'logical AND', doc: 'Logical AND.\n\n\`\`\`byt\nif (x > 0 && y > 0) {\n    print("both positive")\n}\n\`\`\`' }
,{ name: 'or', detail: 'logical OR', doc: 'Logical OR.\n\n\`\`\`byt\nif (x < 0 || y < 0) {\n    print("one negative")\n}\n\`\`\`' }
,{ name: 'not', detail: 'logical NOT', doc: 'Logical NOT.\n\n\`\`\`byt\nif (!flag) {\n    print("not ready")\n}\n\`\`\`' }
,{ name: 'in', detail: 'membership', doc: 'Range or membership.\n\n\`\`\`byt\nfor i in 0..10 {\n    print(i)\n}\n\`\`\`' }
,{ name: '?', detail: 'ternary', doc: 'Ternary conditional.\n\n\`\`\`byt\nlet max = (a > b) ? a : b\nlet status = (ok) ? "yes" : "no"\n\`\`\`' }
]

const TYPES = [
{ name: 'int', detail: 'integer', doc: 'Signed integer.\n\n\`\`\`byt\nvar age: int = 25\nvar score: int = 100\n\`\`\`' }
,{ name: 'float', detail: 'floating point', doc: 'Decimal number.\n\n\`\`\`byt\nvar price: float = 19.99\nvar pi: float = 3.14159\n\`\`\`' }
,{ name: 'bool', detail: 'boolean', doc: 'true or false.\n\n\`\`\`byt\nvar active: bool = true\nvar valid: bool = false\n\`\`\`' }
,{ name: 'string', detail: 'text', doc: 'Sequence of characters.\n\n\`\`\`byt\nvar name: string = "Amash"\nvar msg: string = "Hello"\n\`\`\`' }
,{ name: 'void', detail: 'no return', doc: 'Function returns nothing.\n\n\`\`\`byt\nfn sayHi() -> void {\n    print("hi")\n}\n\`\`\`' }
,{ name: 'Int', detail: 'integer', doc: 'Signed integer (capitalized).\n\n\`\`\`byt\nvar abc: Int = 12\n\`\`\`' }
,{ name: 'Float', detail: 'floating point', doc: 'Decimal number (capitalized).\n\n\`\`\`byt\nvar price: Float = 19.99\n\`\`\`' }
,{ name: 'Bool', detial: 'boolean', doc: 'true or false (capitalized).\n\n\`\`\`byt\nvar flag: Bool = true\n\`\`\`' }
,{ name: 'String', detail: 'text', doc: 'String (capitalized).\n\n\`\`\`byt\nvar name: String = "Amash"\n\`\`\`' }
,{ name: 'Void', detail: 'no return', doc: 'No return type (capitalized).\n\n\`\`\`byt\nfn f() -> Void { }\n\`\`\`' }
]

const BUILTINS = [
{ name: 'print', detail: 'print(...)', doc: 'Prints to console.\n\n\`\`\`byt\nprint("Hello")\nprint("Value: " + x)\nprint(len(arr))\n\`\`\`' }
,{ name: 'len', detail: 'len(c)', doc: 'Collection length.\n\n\`\`\`byt\nlet arr = [1, 2, 3, 4]\nprint(len(arr))\nlet s = "hello"\nprint(len(s))\n\`\`\`' }
,{ name: 'input', detail: 'input()', doc: 'Reads user input.\n\n\`\`\`byt\nlet name = input("Enter name: ")\nprint("Hello " + name)\n\`\`\`' }
,{ name: 'range', detail: 'range()', doc: 'Creates a range.\n\n\`\`\`byt\nfor i in range(0, 10) {\n    print(i)\n}\n\`\`\`' }
,{ name: 'type', detail: 'type()', doc: 'Returns type name.\n\n\`\`\`byt\nprint(type(42))\nprint(type("hi"))\n\`\`\`' }
,{ name: 'str', detail: 'str()', doc: 'Converts to string.\n\n\`\`\`byt\nprint(str(42))\nprint(str(true))\n\`\`\`' }
]

function getFileVariables(document) {
  const vars = new Set()
  const text = document.getText()
  const idRegex = /\b[a-zA-Z_][a-zA-Z0-9_]*\b/g
  let match
  while ((match = idRegex.exec(text)) !== null) {
    vars.add(match[0])
  }
  return Array.from(vars)
}

function applyColors() {
  const config = vscode.workspace.getConfiguration('bytelite')
  const rules = []

  for (const c of COLOR_SCOPES) {
    const color = config.get(`color.${c.id}`) || c.default
    rules.push({ scope: c.scope, settings: { foreground: color } })
  }

  vscode.workspace.getConfiguration('editor').update('tokenColorCustomizations', { textMateRules: rules }, true)
}

async function pickColor(item) {
  const config = vscode.workspace.getConfiguration('bytelite')
  const current = config.get(`color.${item.id}`) || item.default

  const input = await vscode.window.showInputBox({
    prompt: `Enter hex color for ${item.label}`
  , value: current
  , placeHolder: 'e.g. #FF0000'
  , validateInput: (text) => /^#([0-9A-Fa-f]{3}|[0-9A-Fa-f]{6})$/.test(text) ? null : 'bad hex'
  })

  if (input) {
    await config.update(`color.${item.id}`, input, true)
    applyColors()
    vscode.window.showInformationMessage(`Bytelite: ${item.label} set to ${input}`)
  }
}

function activate(context) {
  applyColors()

  context.subscriptions.push(
    vscode.workspace.onDidChangeConfiguration(e => {
      if (e.affectsConfiguration('bytelite.color.')) applyColors()
    })
  )

  const DOCS = {}
  for (const kw of KEYWORDS) DOCS[kw.name] = kw.doc
  for (const t of TYPES) DOCS[t.name] = t.doc
  for (const b of BUILTINS) DOCS[b.name] = b.doc

  context.subscriptions.push(
    vscode.languages.registerCompletionItemProvider('bytelite', {
      provideCompletionItems(document, position) {
        const line = document.lineAt(position).text
        const beforeCursor = line.slice(0, position.character)
        const wordMatch = beforeCursor.match(/[a-zA-Z_][a-zA-Z0-9_]*$/)
        const currentWord = wordMatch ? wordMatch[0] : ''
        const isAfterDot = /\.$/.test(beforeCursor.trimEnd())

        const items = []

        if (!isAfterDot) {
          for (const kw of KEYWORDS) {
            if (kw.name.toLowerCase().startsWith(currentWord.toLowerCase())) {
              const item = new vscode.CompletionItem(kw.name, vscode.CompletionItemKind.Keyword)
              item.detail = kw.detail
              item.documentation = new vscode.MarkdownString(kw.doc)
              items.push(item)
            }
          }
          for (const t of TYPES) {
            if (t.name.toLowerCase().startsWith(currentWord.toLowerCase())) {
              const item = new vscode.CompletionItem(t.name, vscode.CompletionItemKind.TypeParameter)
              item.detail = t.detail
              item.documentation = new vscode.MarkdownString(t.doc)
              items.push(item)
            }
          }
          for (const b of BUILTINS) {
            if (b.name.toLowerCase().startsWith(currentWord.toLowerCase())) {
              const item = new vscode.CompletionItem(b.name, vscode.CompletionItemKind.Function)
              item.detail = b.detail
              item.documentation = new vscode.MarkdownString(b.doc)
              items.push(item)
            }
          }
          for (const v of getFileVariables(document)) {
            if (v.toLowerCase().startsWith(currentWord.toLowerCase())) {
              const item = new vscode.CompletionItem(v, vscode.CompletionItemKind.Variable)
              item.detail = 'Variable'
              item.documentation = new vscode.MarkdownString('Defined in this file')
              items.push(item)
            }
          }
        }

        return items
      }
    })
  )

  context.subscriptions.push(
    vscode.languages.registerHoverProvider('bytelite', {
      provideHover(document, position) {
        const wordRange = document.getWordRangeAtPosition(position)
        if (!wordRange) return null
        const word = document.getText(wordRange)
        const doc = DOCS[word]
        if (!doc) return null
        return new vscode.Hover(new vscode.MarkdownString(doc), wordRange)
      }
    })
  )

  context.subscriptions.push(
    vscode.commands.registerCommand('bytelite.configureColors', async () => {
      const picked = await vscode.window.showQuickPick(COLOR_SCOPES.map(c => ({
        label: c.label
      , description: c.default
      , id: c.id
      })), {
        title: 'Bytelite: Choose element to recolor'
      , placeHolder: 'Pick a category, then enter a hex color'
      })

      if (picked) {
        const item = COLOR_SCOPES.find(c => c.id === picked.id)
        if (item) {
          const config = vscode.workspace.getConfiguration('bytelite')
          const cur = config.get(`color.${item.id}`) || item.default
          const input = await vscode.window.showInputBox({
            prompt: `Enter hex color for ${item.label}`
          , value: cur
          , placeHolder: 'e.g. #FF0000'
          , validateInput: t => /^#([0-9A-Fa-f]{3}|[0-9A-Fa-f]{6})$/.test(t) ? null : 'bad hex'
          })
          if (input) {
            await config.update(`color.${item.id}`, input, true)
            applyColors()
            vscode.window.showInformationMessage(`Bytelite: ${item.label} set to ${input}`)
          }
        }
      }
    })
  )

  context.subscriptions.push(
    vscode.commands.registerCommand('bytelite.resetColors', async () => {
      const config = vscode.workspace.getConfiguration('bytelite')
      for (const c of COLOR_SCOPES) {
        await config.update(`color.${c.id}`, c.default, true)
      }
      applyColors()
      vscode.window.showInformationMessage('Bytelite: Colors reset to defaults')
    })
  )
}

function deactivate() {}

module.exports = { activate, deactivate }
