"""Standalone Hybrid Lostness CSV viewer (Windows Tkinter + pandas + matplotlib).

Usage:
    py tools/VIEW_HYBRID_CSV.py
    py tools/VIEW_HYBRID_CSV.py tools/output/telemetry_hybrid_diagnostics.csv
    py tools/VIEW_HYBRID_CSV.py tools/output/telemetry_hybrid_diagnostics.csv --check
    py tools/VIEW_HYBRID_CSV.py tools/output/telemetry_hybrid_diagnostics.csv --png tools/output/chart.png

Requires: pandas, matplotlib. Does not import the lostness project at all.
"""

import argparse
from pathlib import Path

try:
    import pandas as pd
    from matplotlib.figure import Figure
except ImportError as exc:
    raise SystemExit(
        f'분석 툴 패키지가 없습니다: {exc}\n설치: py -m pip install pandas matplotlib'
    ) from exc


REQUIRED = {
    'sequence', 'timestamp', 'goal_epoch', 'lost_score', 'lost_threshold',
    'enabled', 'is_lost', 'E', 'H', 'R', 'term_E', 'term_H', 'term_R',
}
NUMERIC = (
    'sequence', 'timestamp', 'goal_epoch', 'lost_score', 'lost_threshold',
    'E', 'H', 'R', 'weight_E', 'weight_H', 'weight_R',
    'weighted_E', 'weighted_H', 'weighted_R',
    'term_E', 'term_H', 'term_R', 'sum_of_terms', 'score_preview',
    'window_samples', 'window_seconds', 'revisit_events',
    'net_progress_cm', 'traveled_window_cm',
)
BOOL = ('enabled', 'is_lost', 'in_grace_period')
TABLE_COLS = (
    'sequence', 'timestamp', 'goal_epoch', 'goal_id', 'phase',
    'E', 'H', 'R', 'term_E', 'term_H', 'term_R',
    'lost_score', 'is_lost',
)


def load_data(path: Path) -> pd.DataFrame:
    df = pd.read_csv(path, encoding='utf-8-sig', dtype={'goal_id': 'string'})
    missing = REQUIRED - set(df.columns)
    if missing:
        raise ValueError('진단 CSV 컬럼 부족: ' + ', '.join(sorted(missing)))
    if df.empty:
        raise ValueError('CSV가 비어 있습니다.')

    for col in NUMERIC:
        if col in df:
            df[col] = pd.to_numeric(df[col], errors='coerce')
    for col in BOOL:
        if col in df:
            df[col] = df[col].astype('string').str.lower().eq('true').fillna(False).astype(bool)
    df['goal_id'] = df['goal_id'].fillna('')
    if 'phase' not in df:
        df['phase'] = ''
    return df.sort_values(['sequence'], kind='stable').reset_index(drop=True)


def summary(df: pd.DataFrame) -> str:
    active = df.loc[df['enabled']]
    peak = active['lost_score'].max() if not active.empty else float('nan')
    lost = int(df['is_lost'].sum())
    return (
        f'{len(df)} frames  |  enabled {len(active)}  |  Lost {lost}'
        f'  |  epochs {df["goal_epoch"].nunique()}'
        f'  |  peak score {peak:.4f}'
    )


def render_chart(figure: Figure, df: pd.DataFrame, title='Hybrid Lostness'):
    """Figure renderer shared by GUI and headless PNG export."""
    figure.clear()
    top, middle, bottom = figure.subplots(3, 1, sharex=True, gridspec_kw={'height_ratios': [1.15, 1, 1]})
    x = df['timestamp'].to_numpy()
    top.plot(x, df['lost_score'], label='Output LostScore', linewidth=1.9)
    if 'score_preview' in df:
        top.plot(x, df['score_preview'], '--', label='Score preview (includes warm-up)', alpha=0.65)
    top.plot(x, df['lost_threshold'], ':', label='Threshold', linewidth=1.4)
    lost_df = df[df['is_lost']]
    if not lost_df.empty:
        top.scatter(lost_df['timestamp'], lost_df['lost_score'], marker='x', s=37, label='is_lost=True', zorder=5)
    top.set_ylabel('Score')
    top.set_ylim(bottom=-0.04, top=max(1.02, df['lost_threshold'].max() + 0.1))
    top.legend(loc='upper right', fontsize=8, ncol=2)
    top.grid(alpha=0.2)

    for name in ('E', 'H', 'R'):
        middle.plot(x, df[name], label=name, linewidth=1.65)
    middle.set_ylabel('Features (0-1)')
    middle.set_ylim(-0.04, 1.04)
    middle.legend(loc='upper right', fontsize=8, ncol=3)
    middle.grid(alpha=0.2)

    # Terms match the exact algorithm: sqrt(term_E + term_H + term_R).
    for name in ('term_E', 'term_H', 'term_R'):
        bottom.plot(x, df[name], label=name, linewidth=1.65)
    bottom.set_ylabel('w * feature²')
    bottom.set_xlabel('Session elapsed time (s)')
    bottom.legend(loc='upper right', fontsize=8, ncol=3)
    bottom.grid(alpha=0.2)

    change = df['goal_epoch'].ne(df['goal_epoch'].shift())
    for _, row in df.loc[change].iterrows():
        t = row['timestamp']
        for ax in (top, middle, bottom):
            ax.axvline(t, linestyle=':', alpha=0.4, linewidth=1)
        goal = row['goal_id'] or '-'
        if len(goal) > 24:
            goal = goal[:21] + '...'
        top.annotate(f'epoch {int(row["goal_epoch"])} / {goal}',
                     (t, 1), xycoords=('data', 'axes fraction'),
                     xytext=(2, 4), textcoords='offset points', fontsize=7, rotation=0)
    figure.suptitle(title, fontsize=12)
    figure.subplots_adjust(top=0.88, left=0.085, right=0.98, bottom=0.08, hspace=0.14)
    return figure


def save_png(df: pd.DataFrame, path: Path):
    fig = Figure(figsize=(12.5, 8.5), dpi=125)
    render_chart(fig, df, title='Hybrid Lostness Diagnostics')
    fig.savefig(path)
    print(f'차트 저장: {path}')


def _display_number(v):
    if pd.isna(v):
        return ''
    if isinstance(v, bool):
        return str(v)
    if isinstance(v, (int, float)):
        return f'{v:.4f}' if isinstance(v, float) else str(v)
    return str(v)


def start_gui(initial_path: Path | None = None):
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk
    from matplotlib.backends.backend_tkagg import FigureCanvasTkAgg, NavigationToolbar2Tk

    root = tk.Tk()
    root.title('Hybrid Lostness — CSV Analyzer')
    root.geometry('1250x880')
    root.minsize(820, 560)
    current = {'data': None, 'file': None}
    var_summary = tk.StringVar(value='Open a *_hybrid_diagnostics.csv file to begin.')
    var_epoch = tk.StringVar(value='All epochs')

    actions = ttk.Frame(root, padding=8)
    actions.pack(fill='x')
    ttk.Label(actions, text='Hybrid Lostness CSV Analyzer', font=('Segoe UI', 12, 'bold')).pack(side='left', padx=(0, 15))
    btn_open = ttk.Button(actions, text='Open CSV')
    btn_open.pack(side='left', padx=(0, 12))
    ttk.Label(actions, text='Epoch:').pack(side='left')
    combo = ttk.Combobox(actions, textvariable=var_epoch, values=['All epochs'], state='readonly', width=15)
    combo.pack(side='left', padx=(5, 12))
    btn_png = ttk.Button(actions, text='Save chart as PNG')
    btn_png.pack(side='left')
    ttk.Label(root, textvariable=var_summary, padding=(10, 2), anchor='w').pack(fill='x')

    pane = ttk.Panedwindow(root, orient='vertical')
    pane.pack(fill='both', expand=True, padx=8, pady=(2, 8))
    plot_frame = ttk.Frame(pane)
    table_frame = ttk.Frame(pane)
    pane.add(plot_frame, weight=3)
    pane.add(table_frame, weight=1)

    figure = Figure(figsize=(11, 7), dpi=95)
    canvas = FigureCanvasTkAgg(figure, master=plot_frame)
    canvas.get_tk_widget().pack(fill='both', expand=True)
    toolbar = NavigationToolbar2Tk(canvas, plot_frame, pack_toolbar=False)
    toolbar.update()
    toolbar.pack(fill='x')

    table = ttk.Treeview(table_frame, columns=TABLE_COLS, show='headings')
    for col in TABLE_COLS:
        table.heading(col, text=col)
        table.column(col, width=105 if col not in ('goal_id', 'phase') else 180, anchor='center')
    table.grid(row=0, column=0, sticky='nsew')
    yscroll = ttk.Scrollbar(table_frame, orient='vertical', command=table.yview)
    yscroll.grid(row=0, column=1, sticky='ns')
    xscroll = ttk.Scrollbar(table_frame, orient='horizontal', command=table.xview)
    xscroll.grid(row=1, column=0, sticky='ew')
    table.configure(yscrollcommand=yscroll.set, xscrollcommand=xscroll.set)
    table_frame.rowconfigure(0, weight=1)
    table_frame.columnconfigure(0, weight=1)

    def current_view():
        df = current['data']
        if df is None:
            return None
        if var_epoch.get() == 'All epochs':
            return df
        return df[df['goal_epoch'] == int(var_epoch.get())].copy()

    def refresh(event=None):
        df = current_view()
        if df is None or df.empty:
            return
        var_summary.set(f'{current["file"].name}  |  {summary(df)}')
        render_chart(figure, df, title='Hybrid Lostness Diagnostics')
        canvas.draw_idle()
        table.delete(*table.get_children())
        for _, row in df.iterrows():
            table.insert('', 'end', values=[_display_number(row.get(col)) for col in TABLE_COLS])

    def open_file(path=None):
        if path is None:
            selected = filedialog.askopenfilename(
                title='Open exported Hybrid diagnostics CSV',
                initialdir=str(Path(__file__).resolve().parent / 'output'),
                filetypes=[('CSV files', '*.csv'), ('All files', '*.*')]
            )
            if not selected:
                return
            path = Path(selected)
        try:
            loaded = load_data(path)
        except Exception as exc:
            messagebox.showerror('Cannot open CSV', str(exc))
            return
        current['data'] = loaded
        current['file'] = path
        values = ['All epochs'] + [str(int(x)) for x in loaded['goal_epoch'].dropna().unique()]
        combo.configure(values=values)
        var_epoch.set('All epochs')
        refresh()

    def export_chart():
        df = current_view()
        if df is None:
            messagebox.showinfo('No file', 'Open a CSV first.')
            return
        suggested = current['file'].stem + '_chart.png'
        result = filedialog.asksaveasfilename(
            title='Save plot', defaultextension='.png', initialfile=suggested,
            initialdir=str(Path(__file__).resolve().parent / 'output'),
            filetypes=[('PNG files', '*.png')]
        )
        if result:
            save_png(df, Path(result))

    btn_open.configure(command=open_file)
    btn_png.configure(command=export_chart)
    combo.bind('<<ComboboxSelected>>', refresh)
    if initial_path:
        root.after(50, lambda: open_file(initial_path))
    root.mainloop()


def main():
    parser = argparse.ArgumentParser(description='Hybrid diagnostics CSV 분석 툴')
    parser.add_argument('input', nargs='?', type=Path)
    parser.add_argument('--check', action='store_true', help='GUI 없이 CSV 확인/요약')
    parser.add_argument('--png', type=Path, help='GUI 없이 PNG 차트 저장')
    args = parser.parse_args()
    if args.check or args.png:
        if args.input is None:
            parser.error('이 옵션에는 CSV 경로가 필요합니다.')
        df = load_data(args.input)
        print(summary(df))
        if args.png:
            save_png(df, args.png)
    else:
        start_gui(args.input)


if __name__ == '__main__':
    main()
