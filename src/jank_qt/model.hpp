#pragma once
#include "kernel.hpp"
#include <QAbstractListModel>
#include <QModelIndex>

// Public-API native base for jank QAbstractListModel implementations. Qt
// calls these virtuals through its vtable, so runtime metadata alone cannot
// provide this class. Handlers live in jank-qt.core and are resolved on every
// call; Qt and this object retain no jank objects.
namespace jqt_model
{
  using jank::runtime::make_box;
  using jank::runtime::object_ref;
  using jank::runtime::jank_nil;

  inline object_ref index_info(QModelIndex const &i)
  {
    return make_box<jqt::persistent_vector>(jqt::native_persistent_vector{
      make_box(i.row()), make_box(i.column()), make_box(jqt::id_of(const_cast<QAbstractItemModel *>(i.model()))) });
  }

  template <typename... Args>
  object_ref call_model(char const *name, Args const... args)
  {
    auto const v{ jank::runtime::__rt_ctx->find_var("jank-qt.model", name) };
    if(!v.is_some()) throw std::runtime_error{ std::string{ "jank-qt: no model var " } + name };
    return v->deref().call(args...);
  }

  inline object_ref role_names(QHash<int, QByteArray> const &names)
  {
    object_ref result{ jank::runtime::obj::persistent_hash_map::empty() };
    for(auto it{ names.begin() }; it != names.end(); ++it)
      result = jank::runtime::assoc(result, make_box(it.key()), jqt::str(QString::fromUtf8(it.value())));
    return result;
  }

  class list_model : public QAbstractListModel
  {
  public:
    using QAbstractListModel::QAbstractListModel;

    int rowCount(QModelIndex const &parent = {}) const override
    {
      if(parent.isValid()) return 0;
      return number("row-count", 0);
    }

    QVariant data(QModelIndex const &i, int role = Qt::DisplayRole) const override
    {
      if(!i.isValid() || i.model() != this) return {};
      QVariant result;
      jqt::guard([&] {
        auto const value{ call_model("model-data", make_box(jqt::id_of(const_cast<list_model *>(this))),
                                        index_info(i), make_box(role)) };
        result = jqt::to_variant(value);
      }, "data", jqt::id_of(const_cast<list_model *>(this)));
      return result;
    }

    bool setData(QModelIndex const &i, QVariant const &value, int role = Qt::EditRole) override
    {
      if(!i.isValid() || i.model() != this) return false;
      bool changed{};
      jqt::guard([&] {
        if(!jank::runtime::truthy(call_model("model-editable", make_box(jqt::id_of(this))))) return;
        changed = jank::runtime::truthy(call_model("model-set-data", make_box(jqt::id_of(this)),
                                                    index_info(i), make_box(role), jqt::to_jank(value)));
      }, "set-data", jqt::id_of(const_cast<list_model *>(this)));
      if(changed) emit dataChanged(i, i, {}); // editing can affect display and derived roles
      return changed;
    }

    Qt::ItemFlags flags(QModelIndex const &i) const override
    {
      Qt::ItemFlags result{ Qt::ItemIsEnabled | Qt::ItemIsSelectable };
      if(!i.isValid()) return Qt::NoItemFlags;
      jqt::guard([&] {
        auto const value{ call_model("model-flags", make_box(jqt::id_of(const_cast<list_model *>(this))),
                                        index_info(i)) };
        if(value.is_nil()) return;
        if(value.get_type() == jank::runtime::object_type::integer
           || value.get_type() == jank::runtime::object_type::small_integer)
          result = Qt::ItemFlags{ static_cast<int>(jank::runtime::to_int(value)) };
        else throw std::runtime_error{ "jank-qt: model flags must return an integer or nil" };
      }, "flags", jqt::id_of(const_cast<list_model *>(this)));
      return result;
    }

    QHash<int, QByteArray> roleNames() const override
    {
      QHash<int, QByteArray> result{ { Qt::DisplayRole, "display" }, { Qt::EditRole, "edit" },
                                     { Qt::ToolTipRole, "toolTip" }, { Qt::CheckStateRole, "checkState" } };
      jqt::guard([&] {
        auto const names{ call_model("model-role-names", make_box(jqt::id_of(const_cast<list_model *>(this)))) };
        if(!jank::runtime::is_map(names)) throw std::runtime_error{ "jank-qt: model roles must be a map" };
        for(auto it{ jank::runtime::seq(names) }; it.is_some(); it = jank::runtime::next(it))
        {
          auto const e{ jank::runtime::first(it) };
          auto const name{ jank::runtime::nth(e, make_box(0)) };
          auto const number{ jank::runtime::nth(e, make_box(1)) };
          if(name.get_type() != jank::runtime::object_type::persistent_string)
            throw std::runtime_error{ "jank-qt: model role names must be strings" };
          result[static_cast<int>(jank::runtime::to_int(number))] =
            jank::runtime::to_string(name).c_str();
        }
      }, "roles", jqt::id_of(const_cast<list_model *>(this)));
      return result;
    }

    object_ref roles() { return role_names(roleNames()); }

    void begin_reset() { beginResetModel(); }
    void end_reset() { endResetModel(); }
    void begin_insert(int first, int last)
    {
      if(first < 0 || last < first || first > rowCount())
        throw std::runtime_error{ "jank-qt: invalid insertion range" };
      beginInsertRows({}, first, last);
    }
    void end_insert() { endInsertRows(); }
    void begin_remove(int first, int last)
    {
      if(first < 0 || last < first || last >= rowCount())
        throw std::runtime_error{ "jank-qt: invalid removal range" };
      beginRemoveRows({}, first, last);
    }
    void end_remove() { endRemoveRows(); }
    void changed(int first, int last, jqt::object_ref roles)
    {
      if(first < 0 || last < first || last >= rowCount())
        throw std::runtime_error{ "jank-qt: invalid changed range" };
      QVector<int> selected;
      for(auto it{ jank::runtime::seq(roles) }; it.is_some(); it = jank::runtime::next(it))
        selected.push_back(static_cast<int>(jank::runtime::to_int(jank::runtime::first(it))));
      emit dataChanged(index(first, 0), index(last, 0), selected);
    }

  private:
    int number(char const *operation, int fallback) const
    {
      int result{ fallback };
      jqt::guard([&] {
        auto const value{ call_model(operation, make_box(jqt::id_of(const_cast<list_model *>(this)))) };
        if(value.get_type() != jank::runtime::object_type::integer
           && value.get_type() != jank::runtime::object_type::small_integer)
          throw std::runtime_error{ "jank-qt: model row-count must return an integer" };
        auto const n{ jank::runtime::to_int(value) };
        if(n < 0 || n > std::numeric_limits<int>::max())
          throw std::runtime_error{ "jank-qt: model row-count is out of range" };
        result = static_cast<int>(n);
      }, operation, jqt::id_of(const_cast<list_model *>(this)));
      return result;
    }
  };

  inline bool registered = jqt::register_class("JankListModel", [] { return new list_model; });
  inline long long make(long long parent)
  {
    return jqt::make("JankListModel", parent);
  }
  inline list_model *get(long long id)
  {
    auto *m{ dynamic_cast<list_model *>(jqt::object(id)) };
    if(!m) throw std::runtime_error{ "jank-qt: object is not a JankListModel" };
    return m;
  }
  inline void begin_reset(long long id) { get(id)->begin_reset(); }
  inline void end_reset(long long id) { get(id)->end_reset(); }
  inline void begin_insert(long long id, int first, int last) { get(id)->begin_insert(first, last); }
  inline void end_insert(long long id) { get(id)->end_insert(); }
  inline void begin_remove(long long id, int first, int last) { get(id)->begin_remove(first, last); }
  inline void end_remove(long long id) { get(id)->end_remove(); }
  inline void changed(long long id, int first, int last, jqt::object_ref roles) { get(id)->changed(first, last, roles); }
  inline object_ref roles(long long id) { return get(id)->roles(); }

  inline void view_model(long long view, long long model)
  {
    auto *v{ qobject_cast<QAbstractItemView *>(jqt::object(view)) };
    if(!v) throw std::runtime_error{ "jank-qt: model view must be a QAbstractItemView" };
    v->setModel(get(model));
  }
  inline object_ref current_index(long long view)
  {
    auto *v{ qobject_cast<QAbstractItemView *>(jqt::object(view)) };
    if(!v) throw std::runtime_error{ "jank-qt: model view must be a QAbstractItemView" };
    auto const i{ v->currentIndex() };
    return i.isValid() ? index_info(i) : jank_nil;
  }
  inline void set_current_index(long long view, int row)
  {
    auto *v{ qobject_cast<QAbstractItemView *>(jqt::object(view)) };
    if(!v) throw std::runtime_error{ "jank-qt: model view must be a QAbstractItemView" };
    if(!v->model()) throw std::runtime_error{ "jank-qt: view has no model" };
    v->setCurrentIndex(v->model()->index(row, 0));
  }
  inline void edit_index(long long view, int row)
  {
    auto *v{ qobject_cast<QAbstractItemView *>(jqt::object(view)) };
    if(!v) throw std::runtime_error{ "jank-qt: model view must be a QAbstractItemView" };
    if(!v->model()) throw std::runtime_error{ "jank-qt: view has no model" };
    v->edit(v->model()->index(row, 0));
  }
}
