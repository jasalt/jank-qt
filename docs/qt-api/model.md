# List models

`cljn-qt.model` implements the virtual methods of a native `QAbstractListModel`
in ClojureNative. It uses public Qt APIs: no moc, private headers, or dynamic metadata.
Run `./dev model-demo` (REPL) or `./run model-demo` (AOT).

```clojure
(require '[cljn-qt.core :as qt] '[cljn-qt.model :as model])
(defn rows [id] (count (qt/state id :items [])))
(defn cell [id {:keys [row]} role]
  (when (= role :display) (nth (qt/state id :items []) row)))
;; Inside Qt setup:
(let [w (qt/make :QWidget {:layout :vbox})
      v (qt/make :QListView {} w)
      m (model/make {:row-count #'rows :data #'cell} w)]
  (qt/assoc-state! m :items ["One" "Two"])
  (model/attach! v m)
  (qt/show! w))
```

Handlers receive the model handle. Indexes are **snapshots** `{:row :column
:model id}`, not persistent references; invalid indexes convert to nil.
Standard roles are keywords (`:display`, `:edit`, `:tool-tip`, etc.). Custom
roles are integers >=256, declared as `:roles {256 "priority"}`. Data uses
kernel QVariant conversion. Arbitrary Qt decoration/font/brush types aren't
supported by that converter yet. Other ClojureNative values (records, functions,
atoms) pass through a custom role unchanged, for ClojureNative code reading the
model; Qt's views can't display them.

Optional `:set-data` takes `[id index role value]` and returns truthy on
success; the wrapper then emits `dataChanged` for all roles. Optional `:flags`
returns a set such as `#{:enabled :selectable :editable}` or an integer mask.
Without explicit flags, models with `:set-data` are editable. Pass vars for
live REPL redefinition. Handlers and backing data live in object state and
are released on destruction. Reserve `:model-handlers` in that state.

## Notifications

- `(model/reset! id f)` wraps `(f)` in reset notifications.
- `(model/insert! id first last f)` / `(model/remove! ...)` wrap backing-data
  changes in Qt's inclusive row-range notifications.
- `(model/changed! id first last)` notifies all roles after data changes;
  optionally pass a vector of role keywords/numbers.
- `layout-changed!` currently uses a reset, invalidating selection. It does
  **not** implement persistent-index remapping.

Mutation callbacks must succeed and change exactly the announced rows.
`finally` balances notification pairs, but cannot roll back external data
or repair an incorrect row count. Never mutate the model recursively from
its notification handlers. All API operations run on the GUI thread;
virtuals must return promptly and must not wait on workers needing Qt.

`attach!` accepts an item view, not a combo box, and does not transfer model
ownership. Parent the model to the window or explicitly destroy it.
`current-index`, `set-current!`, and `edit!` operate on the view.

The inherited model signals work with `qt/on!`. Its keyword form selects
the shortest overload: `:data-changed` supplies two indexes. Use the exact
Qt signature when needing a different overload (not all Qt container types
have kernel converters).

The model class is generated with [`defwidget`](widget.md); use it
directly for a list model with its own overrides. This is a list-model base
only, not runtime inheritance. Table/tree
models, fetchMore, drag/drop, sorting proxies, persistent-index APIs, and
custom header data remain outside this first implementation.
