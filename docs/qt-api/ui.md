# Declarative UI

`cljn-qt.ui` builds widget trees from data and keeps them in sync with a view
function. The design and its rules are in the
[ADR](../adr/2026-12-09-declarative-ui-reconciliation.md).

```clojure
(require '[cljn-qt.core :as qt] '[cljn-qt.ui :as ui])
```

## `build`: data to widgets, once

```clojure
(let [{:keys [root ids]}
      (ui/build
        [:QWidget {:layout [:vbox {:spacing 6 :margins 8}] :window-title "Login"}
         [:QLabel {:text "Name"}]
         [:QLineEdit {:id :name :on {:return-pressed #(submit!)}}]
         [:QWidget {:layout :grid}
          [:QLabel {:text "Remember" :cell [0 0]}]
          [:QCheckBox {:id :remember :cell [0 1]}]
          [:QPushButton {:text "OK" :cell [1 0 1 2] :on {:clicked #(submit!)}}]]])]
  (qt/show! root)
  (qt/get (:name ids) :text))
```

| Key | Meaning |
|---|---|
| any property | as `qt/set!` (`:text`, `:enabled`, `:window-title`, …) |
| `:id` | the object id is returned in `:ids` under this keyword |
| `:key` | identity among siblings, for `mount!` |
| `:layout` | `:vbox`, `:hbox`, `:grid`, or `[kind {:spacing n :margins n-or-[l t r b]}]` |
| `:on` | `{signal handler}`, connected with `qt/on!`. A keyword picks the overload with the fewest arguments (`:clicked` gets none); a signature string picks one exactly (`"clicked(bool)"` gets the checked state) |
| `:cell` | `[row col]` or `[row col rows cols]` in a parent grid |
| `:stretch` | stretch factor in a parent box layout |

Props may be omitted (`[:QLabel]`). Children can be seqs (`(for …)`) and
`nil`s, which are skipped, so `(when show? [:QLabel …])` works.
`(ui/build node parent)` builds into an existing widget.

A bad class, property, value or node shape throws. Everything already created
for that build is destroyed first.

## `mount!`: keep a tree in sync

```clojure
(defonce state (atom {:title "Todo" :next-id 2
                      :items [{:id 0 :text "milk"} {:id 1 :text "eggs"}]}))
(defonce app (atom nil))

(defn add-item! [text]
  (swap! state (fn [{:keys [next-id] :as s}]
                 (-> s (update :items conj {:id next-id :text text})
                       (update :next-id inc)))))

(defn view []
  (let [{:keys [title items]} @state]
    [:QWidget {:layout :vbox :window-title title}
     [:QLineEdit {:id :input
                  :on {:return-pressed
                       #(let [input (:input (ui/ids @app))]
                          (add-item! (qt/get input :text))
                          (qt/set! input :text ""))}}]
     (for [{:keys [id text]} items]
       [:QLabel {:key id :text text}])]))

(reset! app (ui/mount! nil view {:watch [state]}))
(qt/show! (ui/root @app))
```

- Changing a watched atom schedules one render on the GUI thread. Several
  changes in one turn cause one render.
- `(ui/render! m)` renders now. `(ui/ids m)`, `(ui/root m)` and
  `(ui/stats m)` (renders, created, destroyed, moved) inspect the mount.
  `(ui/unmount! m)` destroys the tree.
- Matched widgets are kept. Only props whose *described* value changed are
  written, so typed text, selection, scroll and focus survive renders.
  `qt/set!` also skips a write when Qt already holds an equal value, so a
  controlled input (`:text @s` with `:text-edited #(reset! s %)`) keeps its
  cursor and undo history.
- Give list children a `:key`. Reordering then moves widgets instead of
  recreating them. Keys must be unique among siblings (a duplicate throws), so
  use a stable id rather than display text.
- An omitted prop is left as it is; `nil` resets it to Qt's default.
- `:on` handlers are replaced on each render, never stacked. Handlers added
  with `qt/on!` under your own keys are left alone.
- A throwing view goes to `qt/on-error` with `:phase :render`, and the tree
  keeps its last good state. Invalid duplicate IDs or sibling keys are also
  rejected before mutation. If applying a valid description fails after Qt
  was modified, the next successful render replaces the root. Re-read
  `ui/root` and `ui/ids`; Qt-local state is not preserved on that recovery.
  A mount inside a parent layout is re-added at the end of that layout.
- `:cell` applies only to children of a `:grid` layout; elsewhere it is
  ignored.
- For widget-owned background work, pass `{:owner id}` to `task/start!`. The
  task is cancelled when a render removes the widget.

Redefining `view` at the REPL takes effect on the next render. Pass the var
(`#'view`) to `mount!` so the newest definition is always used.

## Limits

- A node's layout kind can't change in place; give it a new `:key` to replace
  it.
- Moving a widget to another parent recreates it.
- Item views (`QListView`, `QComboBox` items) are populated through
  [models](model.md) or their own APIs, not children.
- In a closure that is the value of a `let` in a view, write
  `(fn [] …)` instead of `(fn [& _] …)`. A ClojureNative bug rejects variadic closures
  there ([ClojureNative issues](../clojurenative-issues.md)).
