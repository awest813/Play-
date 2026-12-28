import React from 'react';
import ReactDOM from 'react-dom';
import './index.css';
import App from './App';
import reportWebVitals from './reportWebVitals';
import { Provider } from "react-redux";
import { store, init, installPossible, newVersionFound } from "./Actions";
import { keepOffline, watchInstall } from "./Offline";

// Render first so #outputCanvas exists before the module calls initVm.
ReactDOM.render(
  <React.StrictMode>
    <Provider store={store}>
      <App />
    </Provider>
  </React.StrictMode>,
  document.getElementById('root')
);

watchInstall((canInstall) => store.dispatch(installPossible(canInstall)));
// The page needs the connection more until it's ready. An update may be what
// makes it work, so this doesn't depend on the result.
store.dispatch(init()).then(() => keepOffline(() => store.dispatch(newVersionFound())));

// If you want to start measuring performance in your app, pass a function
// to log results (for example: reportWebVitals(console.log))
// or send to an analytics endpoint. Learn more: https://bit.ly/CRA-vitals
reportWebVitals();
