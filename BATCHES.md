# Numbered feature backlog

Batches contain 25 items, preserving the user's order. A code implementation is not
an interactive verification claim. FEATURE_STATUS.md records limitations and validation.

## 1–25: baseline 0.3.7, with follow-up fixes in 0.3.8
1. Alt+Click multiple cursors
2. Add cursor above/below
3. Rectangular selection
4. Edit all selected occurrences
5. Skip occurrence
6. Split selection into cursors
7. Align at equals
8. Align at a custom separator
9. Prefix selected lines
10. Suffix selected lines
11. Number lines
12. Reverse lines
13. Shuffle lines
14. Collapse blank lines
15. Expand tabs in selection
16. Batch line ending conversion
17. Surround selection
18. Convert quote style and escapes
19. Complete statement
20. Move selection to new file
21. Snippet tab stops
22. Snippet variables
23. Project snippets
24. Snippet import/export
25. Snippet preview

## 26–50: user-accepted 0.3.8 baseline
26. Contextual snippet suggestions
27. Language file templates
28. Class/test/interface templates
29. Custom license header
30. Function documentation generator
31. Emmet-style HTML abbreviations
32. Automatic HTML/XML closing tags
33. Rename paired tags
34. CSS color previews
35. Color picker and HEX/RGB/HSL formats
36. Regex playground
37. Regex capture explanations
38. JSON string encode/decode
39. URL encode/decode
40. Base64 encode/decode
41. JSON validation and error navigation
42. JSON format/minify
43. Optional JSON key ordering
44. CSV table preview
45. CSV separator/encoding selection
46. Edit CSV cells and apply to source
47. Read-only binary Hex viewer
48. Encoding detection and encoded reopening
49. Save As with encoding
50. Read-only archive browsing

## 51–75: 0.3.9 Windows build and automated checks passed; interactive acceptance pending
51. Modified project files
52. Import dependency tree
53. Broken Markdown links
54. Update relative links after moving files
55. Create nested paths
56. Batch rename preview
57. Compare folders
58. Preview and synchronize selected files
59. Shared search/index exclusions
60. Respect gitignore with reveal option
61. Scratch files outside projects
62. Named/color tab groups
63. Move tabs between windows
64. Tear off tab into new window
65. Move tab between groups
66. Nested editor splits
67. Optional synchronized scrolling
68. Independent views of same file
69. Comfortable reading width
70. Presentation mode
71. Temporarily maximize active editor
72. Display-topology window layouts
73. Custom high contrast
74. Active caret spotlight
75. Caret width/blinking settings

## 76–100: 0.4.0 Windows build, native_smoke and installer passed; interactive acceptance pending
76. Line height/letter spacing
77. Arabic/symbol fallback font
78. Font glyph availability checks
79. Markdown image zoom
80. Markdown heading source navigation
81. Markdown table of contents
82. Markdown preview synchronized scrolling
83. Markdown table row editing
84. Standalone HTML export
85. Markdown PDF export
86. Print templates/optional line numbers
87. Print selection
88. Print filename/date headers
89. Compare project settings
90. Git-trackable project settings
91. Per-project interpreter/compiler
92. Select virtual environment
93. Task environment variables
94. Task input file
95. Timestamped task output
96. Search terminal/task output
97. Long task completion notifications
98. Task history/duration/exit status
99. Documented extension command/panel API
100. Isolated extension processes and logs

## 101–150: 0.5.0 Windows build, native_smoke and installer passed; interactive acceptance pending
101. Breadcrumbs
102. Peek definition
103. Peek references
104. Navigation history
105. Incoming calls
106. Outgoing calls
107. Type hierarchy
108. Declaration and implementation navigation
109. Cross-project workspace symbols
110. Current scope highlight
111. Sticky scope header
112. Fold by nesting level
113. Fold comments
114. Fold other blocks
115. Persist folds
116. Diagnostic navigation
117. Server type/value hints
118. Server parameter hints
119. Scope nesting depth
120. Matching bracket navigation/selection
121. Server dashboard
122. Response latency
123. Independent restart
124. Bounded optional crash restart
125. Server configuration check
126. Extension/profile associations
127. Project-specific server commands
128. Previewed diagnostic report export
129. Server progress/cancellation
130. Previewed workspace rename edits
131. Server extract function actions
132. Server extract variable/constant actions
133. Code action menu and line indicator
134. Server fix-all action
135. Organize imports
136. Missing import quick fixes
137. Changed-region formatting
138. Project/language formatter selection
139. Formatting previews
140. Independent LSP feature controls
141. Multiline project search
142. Multi-file replacement preview
143. Checked replacement selection
144. Named saved searches
145. Search history and clear
146. Open-editor scope
147. Dirty/Git-modified scope
148. Current lexical block scope
149. Optional lexical non-code exclusion
150. Language/extension result filtering

## 151–250: development 0.6.0

See docs/BATCH_151_250_AR.md for limits and manual acceptance checks.

151. Folder and size search filters
152. Group search results by folder
153. Per-file result counts
154. Pin independent result sets
155. Cancel search and retain partial results
156. Filename glob and regex search
157. Fuzzy ordering of workspace symbols
158. Ignore Arabic diacritics
159. Normalize Arabic Alef and Ya
160. Export results as CSV or JSON
161. Recovery center
162. Periodic dirty snapshots
163. Bounded local save history
164. Compare saved versions
165. Restore selected history text
166. Review external changes
167. Conservative three-way merge
168. Atomic save
169. Retry failed network save
170. Recovery on save failure
171. Detailed save errors
172. Detect duplicate file identity
173. Warn when open in another window
174. Reopen closed files
175. Restore cursor selection and scroll
176. Named sessions
177. Preview session files
178. Select files to restore
179. Open session in another window
180. Clean recovery storage
181. Git line markers
182. Preview Git hunk
183. Discard hunk
184. Stage hunk
185. Unstage hunk
186. Review staged commit
187. Commit templates
188. File history
189. Blame
190. Compare branch or commit
191. Branch comparison
192. Three-way conflict editor
193. Navigate and validate conflicts
194. Create and switch branches
195. Stash operations
196. Ignored-file reasons
197. Multiple repository chooser
198. Worktree management
199. Show hooks output
200. Local review notes
201. libvterm terminal engine
202. Alternate screen and TUI protocol support
203. Shell profiles
204. Discover installed Windows shells
205. Terminal at current file
206. Terminal at Explorer folder
207. Move live terminal session
208. Rename terminal tabs
209. Foreground process name
210. File and line terminal links
211. Web terminal links
212. Bracketed paste
213. Confirm multiline paste
214. Bounded scrollback
215. Clear screen with optional history
216. Restore terminal metadata without executing
217. Sequential task graph
218. Task dependencies
219. Bounded parallel tasks
220. Compiler diagnostics in Problems
221. DAP transport
222. Project debug configuration
223. Toggle breakpoints
224. Conditional breakpoints
225. Hit-count breakpoints
226. Logpoints
227. Persist breakpoints
228. Thread and call stack view
229. Scopes and lazy variables
230. Watches
231. Evaluate expressions
232. Set variable when supported
233. Step and pause controls
234. Debug arguments environment and reverse stdin
235. Attach to process
236. Test discovery
237. Run selected tests or groups
238. Rerun failed tests
239. Test duration failure and source
240. LCOV and Cobertura coverage
241. Multiple workspace roots
242. Per-root settings
243. EditorConfig core properties
244. Setting provenance
245. Suggest build commands
246. Inspect tool versions
247. WSL project and LSP URI mapping
248. Background filesystem watching
249. Reparse changed files only
250. Persistent per-root indexes

## 251–275: 0.6.1 Windows build, native_smoke and installer passed; interactive acceptance pending

Implementation and automated validation tracked in FEATURE_STATUS.md.

251. Separate indexing worker process
252. Pause and resume indexing
253. Index and open-file memory budgets
254. Index progress and errors panel
255. Detect and review generated folder exclusions
256. Optional cycle-safe symlink traversal
257. Explorer file sizes and sorting
258. Workspace favorites
259. Recycle bin deletion without permanent fallback
260. Move destination and conflict preview
261. Search registered settings
262. Show modified settings only
263. Reset setting or section
264. Import/export settings with diff preview
265. Named settings profiles
266. Live theme editor
267. Syntax token category colors
268. Per-language font spacing and wrapping
269. Focused editor and panel indicator
270. Optional editor focus mode
271. Recent commands
272. Pinned commands
273. Disabled command explanation
274. Shortcut conflict listing
275. Two-step keyboard shortcuts

## 276–300: planned, not included in 0.6.1

276. Full keyboard UI navigation
277. Screen-reader labels
278. Independently configurable hit-area sizes
279. Reduced-motion preference
280. Mixed Arabic/English direction
281. Performance panel with memory CPU and background tasks
282. Optional file-open and tab-switch timing
283. Interface freeze detection and tracing
284. Repeatable large-project benchmarks
285. Explicit large-file reduced-feature mode
286. Progressive file loading with responsive UI
287. Cancel large-file opening or analysis
288. Syntax highlighting line-length limit
289. Reuse analysis while file content is unchanged
290. Cache size inspection and cleanup in Settings
291. Untrusted workspace mode blocking automatic tasks/extensions
292. Preview project programs and commands before trust
293. Warn about hidden Unicode and suspicious direction controls
294. Highlight nonbreaking spaces and zero-width characters
295. Preview and export a local crash report
296. Optional update check with release notes before download
297. Portable package independent of the installer
298. Linux and macOS build and smoke CI alongside Windows
299. Extension app/API version compatibility management
300. Safe Mode with temporary settings and no extensions
